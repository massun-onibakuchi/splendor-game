"""Exercise live play, replay, archives and loopback boundaries."""

from __future__ import annotations

import copy
import json
import time
import urllib.error
import urllib.request

import pytest

HUMAN = {"kind": "human"}
CLOCK = {"initial_ms": 600_000, "increment_ms": 10_000, "timeout": "eliminate"}


def _get(url: str) -> dict:
    with urllib.request.urlopen(url) as response:
        return json.load(response)


def _post(url: str, body: dict) -> tuple[int, dict]:
    request = urllib.request.Request(
        url, data=json.dumps(body).encode(), headers={"Content-Type": "application/json"},
        method="POST",
    )
    try:
        with urllib.request.urlopen(request) as response:
            return response.status, json.load(response)
    except urllib.error.HTTPError as error:
        return error.code, json.load(error)


def _agent(url: str, ponder: bool = False, actor: int = 0) -> dict:
    label = _get(url + "api/config")["actors"][actor]["label"]
    return {"kind": "agent", "actor": label, "ponder": ponder}


def _new_match(url: str, seats: list[dict], time_control: dict, *, start: bool = True) -> int:
    status, body = _post(url + "api/match", {
        "seats": seats, "time_control": time_control, "show_analysis": True, "seed": "20261007",
    })
    assert status == 200, body
    match = _get(url + "api/state")["match_id"]
    if start:
        assert _post(url + "api/start", {"match_id": match})[0] == 200
    return match


def _until(predicate, url: str, query: str = "", timeout: float = 60) -> dict:
    deadline = time.monotonic() + timeout
    while True:
        state = _get(url + "api/state" + query)
        if predicate(state):
            return state
        assert time.monotonic() < deadline, state["status"]
        time.sleep(0.05)


def _paused_game(url: str, time_control: dict) -> dict:
    """Pause and export after three human decisions."""
    match = _new_match(url, [HUMAN, _agent(url)], time_control)
    for _ in range(3):
        state = _until(lambda state: state["choices"], url, f"?match={match}")
        body = {"match_id": match, "key": state["choices"][0]["key"], "revision": state["revision"]}
        assert _post(url + "api/play", body)[0] == 200
    _until(lambda state: state["choices"], url, f"?match={match}")
    assert _post(url + "api/pause", {"match_id": match})[0] == 200
    return _get(url + "api/export.json")


@pytest.fixture(scope="module")
def paused_log(board_url: str) -> dict:
    return _paused_game(board_url, CLOCK)


def test_an_agent_answers_each_human_move_with_its_reported_search(
    board_url, board_archive, paused_log
) -> None:
    archived = json.loads((board_archive / f"{paused_log['game_id']}.json").read_text())
    for log in (paused_log, archived):
        assert [seat["kind"] for seat in log["seats"]] == ["human", "agent"]
        assert log["log_schema"] == "splendor-match-log-v2"
        searches = [report["search"] for report in log["reports"] if report["search"]]
        assert len(searches) == 3
        for search in searches:
            assert search["kind"] == "move" and search["seat"] == 1
    # Archives keep reports that seat exports redact.
    for mine, theirs in zip(paused_log["reports"], archived["reports"], strict=True):
        if theirs["search"] is None:
            continue
        assert theirs["search"]["simulations"] >= 1
        if theirs["search"]["concealed"]:
            assert mine["search"] == {"kind": "move", "seat": 1, "concealed": True}
        else:
            assert mine["search"] == theirs["search"]


def test_an_exact_log_restarts_paused_with_its_reports(board_url, paused_log) -> None:
    assert _post(board_url + "api/restore", {"log": paused_log})[0] == 200
    state = _get(board_url + "api/state")
    assert state["status"] == "paused"
    restored = _get(board_url + "api/export.json")
    assert restored["record"] == paused_log["record"]
    assert restored["reports"] == paused_log["reports"]


def test_a_forged_record_does_not_restore(board_url, paused_log) -> None:
    forged = copy.deepcopy(paused_log)
    forged["record"]["decisions"][0] = "main|pass_forced|d=0,0,0,0,0,0|p=0,0,0,0,0,0|z=none"
    status, body = _post(board_url + "api/restore", {"log": forged})
    assert status == 409 and "not legal" in body["error"]


def test_running_out_of_time_eliminates_that_seat_and_ends_the_game(board_url) -> None:
    clock = {"initial_ms": 1_000, "increment_ms": 0, "timeout": "eliminate"}
    match = _new_match(board_url, [HUMAN, _agent(board_url)], clock)
    state = _until(lambda state: state["status"] == "finished", board_url, f"?match={match}")
    assert state["result"]["reason"] == "ended"
    assert state["result"]["eliminated"] == [0] and state["result"]["placements"] == [2, 1]


def test_agents_play_each_other_and_a_finished_game_analyzes_review(short_board_url) -> None:
    url = short_board_url
    match = _new_match(url, [_agent(url), _agent(url)], CLOCK)
    state = _until(lambda state: state["status"] == "finished", url, f"?match={match}")
    assert state["result"]["reason"] == "max_game_plies"
    assert all(step["search"] for step in state["log"] if not step["forced"])
    assert _post(url + "api/analyze", {"match_id": match, "history_index": 0})[0] == 200
    review = _until(lambda state: state["thinking"]["review"], url, f"?match={match}")["thinking"]["review"]
    assert review["position"] == 0 and review["kind"] == "move"
    status, body = _post(url + "api/analyze", {"match_id": match, "history_index": 10_000})
    assert status == 409 and "no such position" in body["error"]
    label = _get(url + "api/config")["actors"][0]["label"]
    assert _post(url + "api/grade", {"match_id": match, "actor": label})[0] == 200
    decisions = [step["action_key"] for step in state["log"] if not step["forced"]]
    _until(lambda state: state["thinking"]["grading"]["done"] == len(decisions), url, f"?match={match}")
    grades = _get(url + f"api/grades?match={match}&since=0")
    assert grades["total"] == len(decisions)
    assert [grade["played"] for grade in grades["grades"]] == decisions
    assert _get(url + f"api/grades?match={match}&since=2")["grades"] == grades["grades"][2:]


def test_agents_that_only_decide_play_without_reports(short_board_url) -> None:
    url = short_board_url
    silent = _agent(url, ponder=True, actor=1)
    match = _new_match(url, [silent, HUMAN, silent], CLOCK)
    for _ in range(2):
        state = _until(lambda state: state["choices"], url, f"?match={match}&seat=1")
        body = {"match_id": match, "key": state["choices"][0]["key"], "revision": state["revision"]}
        assert _post(url + "api/play", body)[0] == 200
    state = _until(lambda state: state["choices"], url, f"?match={match}&seat=1")
    agent_moves = [step for step in state["log"] if step["actor"] != 1 and not step["forced"]]
    assert len(agent_moves) >= 4
    assert all(step["search"] is None and step["ponder"] is None for step in state["log"])
    assert state["last_search"] is None and state["error"] is None


def test_humans_share_a_board_from_their_own_perspectives(board_url) -> None:
    match = _new_match(board_url, [HUMAN, HUMAN], CLOCK)
    for revision in range(4):
        actor = _get(board_url + f"api/state?match={match}")["board"]["current_player"]
        other = _get(board_url + f"api/state?match={match}&seat={1 - actor}")
        assert other["perspective"] == 1 - actor and other["choices"] == []
        mine = _get(board_url + f"api/state?match={match}&seat={actor}")
        assert [seat["name"] for seat in mine["seats"]] == ["Human 1", "Human 2"]
        body = {"match_id": match, "key": mine["choices"][0]["key"], "revision": revision}
        assert _post(board_url + "api/play", body)[0] == 200
    assert _get(board_url + f"api/state?match={match}")["thinking"]["kind"] is None


def test_the_archive_counts_agents_against_humans(board_url, paused_log) -> None:
    listing = _get(board_url + "api/archive")
    games = {game["game_id"]: game for game in listing["games"]}
    assert paused_log["game_id"] in games
    records = {record["identity"]: record for record in listing["records"]}
    assert records["scripted-v1"]["unfinished"] >= 1
    assert _post(board_url + "api/restore", {"game_id": paused_log["game_id"]})[0] == 200


def test_archive_save_failure_keeps_the_pending_decision(human_match):
    match, archive = human_match
    archive.root.write_text("not a directory")
    with pytest.raises(OSError):
        match.start()
    archive.root.unlink()
    state = json.loads(match.state(0, None))
    assert state["status"] == "running"
    saved = json.loads(archive.load(match.game_id))
    assert saved["record"]["decisions"] == [step["action_key"] for step in state["log"] if not step["forced"]]
    assert saved["game_id"] == match.game_id


def test_unreadable_game_does_not_break_archive_records(tmp_path, paused_log):
    from splendor_play import Archive, MATCH_LOG_SCHEMA

    archive = Archive(tmp_path, log_contract=MATCH_LOG_SCHEMA)
    archive.save("valid", json.dumps(paused_log))
    unplaced = {**paused_log["record"], "result": {"reason": "ended", "placements": "bad"}}
    archive.save("bad", json.dumps({**paused_log, "record": unplaced}))
    listing = json.loads(archive.listing())
    assert listing["games"][0]["game_id"] == paused_log["game_id"]
    assert "unreadable" in listing["games"][1]
    assert listing["records"][0]["unfinished"] == 1


def _status(url: str, headers: dict[str, str] | None = None) -> int:
    request = urllib.request.Request(url, headers=headers or {})
    try:
        with urllib.request.urlopen(request) as response:
            return response.status
    except urllib.error.HTTPError as error:
        return error.code


def test_the_board_is_served_from_its_own_directory_only(board_url, board_static) -> None:
    with urllib.request.urlopen(board_url) as response:
        assert response.read() == (board_static / "index.html").read_bytes()
        assert response.headers["Content-Type"] == "text/html; charset=utf-8"
    assert _status(board_url + "app.js") == 200
    for path in ("nested/hidden.js", "../index.html", "%2e%2e/pyproject.toml", "missing.js"):
        assert _status(board_url + path) == 404


def test_an_allowlisted_asset_cannot_be_redirected_outside_the_board(board_url, board_static, tmp_path):
    outside = tmp_path / "private.js"
    outside.write_text("private")
    path = board_static / "replaceable.js"
    path.unlink()
    path.symlink_to(outside)
    try:
        assert _status(board_url + path.name) == 404
    finally:
        path.unlink()
        path.write_text("export {};")


def test_a_foreign_host_or_origin_cannot_drive_the_match(board_url) -> None:
    port = board_url.rsplit(":", 1)[1].rstrip("/")
    assert _status(board_url + "api/config", {"Host": f"evil.example:{port}"}) == 403
    assert _status(board_url + "api/config", {"Origin": "http://evil.example"}) == 403
    request = urllib.request.Request(
        board_url + "api/match", data=b"{}", headers={"Content-Type": "text/plain"}, method="POST"
    )
    try:
        urllib.request.urlopen(request)
    except urllib.error.HTTPError as error:
        assert error.code == 415
    else:
        raise AssertionError("a non-JSON mutation was accepted")
