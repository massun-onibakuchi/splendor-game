"""Check columnar choices, observations crossing a process boundary, results and catalogs."""

from __future__ import annotations

import gc
import json
import struct

import pytest

from splendor_game import (
    ACTION_KINDS, NO_ACTION, OBSERVATION_BYTES, OBSERVATION_DTYPE, STANDARD_CATALOG,
    ACTION_FAMILIES, NO_CARD, NO_FIELD, PHASES, PRIMARY_FAMILIES, Catalog, Episode,
    Observation, Referee, TimeControl, derive64,
)

MAX_GAME_PLIES = 160
ABSENT = 0xFF


def _episode(seed: int, players: int = 2) -> Episode:
    return Episode(
        Catalog.standard(), players, MAX_GAME_PLIES * players // 2, derive64(seed, "setup"),
        derive64(seed, "episode"),
    )


def _field(value: int, absent: int = NO_FIELD) -> int | None:
    return None if value == absent else value


def _key_fields(key: str) -> dict:
    """A choice key's fields (docs/specs/staged-actions.md#keys)."""
    phase, *parts = key.split("|")
    if phase == "cleanup":
        fields = dict(part.split("=") for part in parts)
        return {"phase": phase, "returned": [int(x) for x in fields["d"].split(",")],
                "noble_slot": None if fields["n"] == "-" else int(fields["n"])}
    family, *parts = parts
    fields = dict(part.split("=") for part in parts)
    optional = {name: int(fields[name]) if name in fields else None for name in "tsrc"}
    slot = optional["s"]
    return {
        "phase": phase, "family": family,
        "delta": [int(x) for x in fields["d"].split(",")],
        "payment": [int(x) for x in fields["p"].split(",")],
        "tier": optional["t"], "reserve_slot": optional["r"], "card": optional["c"],
        "market_slot": None if slot is None else (optional["t"] - 1) * 4 + slot,
    }


def test_the_choice_table_is_the_keys_column_by_column() -> None:
    episode = _episode(3)
    decisions = 0
    while not episode.is_terminal():
        table = {name: column.tolist() for name, column in episode.choice_table().items()}
        keys = episode.choices()
        assert len(keys) == episode.choice_count() == len(table["phase"])
        for row, key in enumerate(keys):
            choice = _key_fields(key)
            assert PHASES[table["phase"][row]] == choice["phase"]
            if choice["phase"] == "cleanup":
                assert ACTION_FAMILIES[table["family"][row]] == "cleanup"
                assert table["returned"][row] == choice["returned"]
                assert _field(table["noble_slot"][row]) == choice["noble_slot"]
                assert table["primary"][row] == NO_FIELD
                continue
            assert PRIMARY_FAMILIES[table["primary"][row]] == choice["family"]
            assert table["token_delta"][row] == choice["delta"]
            assert table["payment"][row] == choice["payment"]
            assert _field(table["tier"][row]) == choice["tier"]
            assert _field(table["market_slot"][row]) == choice["market_slot"]
            assert _field(table["reserve_slot"][row]) == choice["reserve_slot"]
            assert _field(table["card"][row], NO_CARD) == choice["card"]
            assert bool(table["null_take"][row]) == (
                choice["family"] == "take" and not any(choice["delta"])
            )
        families = {}
        for family, intent in zip(table["family"], table["intent"], strict=True):
            assert families.setdefault(intent, family) == family
        episode.select_index(episode.decision_seed() % episode.choice_count())
        decisions += 1
    assert decisions > 20


def test_index_selection_plays_the_key_selected_game() -> None:
    by_index, by_key = _episode(11), _episode(11)
    while not by_index.is_terminal():
        index = by_index.decision_seed() % by_index.choice_count()
        key = by_key.choices()[index]
        by_index.select_index(index)
        by_key.select(key)
        if not by_index.is_terminal():
            assert by_index.observation(0) == by_key.observation(0)
    assert by_key.is_terminal()
    assert by_index.result() == by_key.result()
    assert by_index.choices() == ()
    with pytest.raises(ValueError, match="finished episode"):
        by_index.choice_table()
    with pytest.raises(ValueError, match="finished episode"):
        by_index.action_space()
    final = by_index.observation(0)
    assert final.finished and not final.acting and final.choices() == ()
    assert Observation.from_bytes(by_index.catalog, final.to_bytes()) == final


def test_an_episode_keeps_its_catalog_alive() -> None:
    episode = _episode(5)
    gc.collect()
    episode.select_index(0)
    assert episode.catalog.payload_sha256 == Catalog.standard().payload_sha256


@pytest.mark.parametrize("players", [2, 3, 4])
def test_factor_paths_select_the_same_decisions_as_keys(players):
    catalog = Catalog.standard()
    factored = Episode(catalog, players, 80, 17, 29)
    keyed = Episode(catalog, players, 80, 17, 29)
    while not factored.is_terminal():
        space = factored.action_space()
        keys = keyed.choices()
        assert sorted(x for x in space["choice"] if x != NO_ACTION) == list(range(len(keys)))
        rows = [i for i, p in enumerate(space["parent"]) if p == NO_ACTION]
        seed = factored.decision_seed()
        row = rows[seed % len(rows)]
        kind = ACTION_KINDS[space["kind"][row]]
        if kind == "reserve" and space["card"][row] == NO_CARD:
            assert 1 <= space["tier"][row] <= 3
            assert keys[space["choice"][row]].startswith("main|reserve_blind|")
        if space["choice"][row] == NO_ACTION:
            children = [i for i, p in enumerate(space["parent"]) if p == row]
            row = children[seed % len(children)]
            assert ACTION_KINDS[space["kind"][row]] == {
                "buy": "pay", "take_coin": "return", "return": "take_noble",
            }[kind]
        index = space["choice"][row]
        factored.select_index(index)
        keyed.select(keys[index])
        if not factored.is_terminal():
            assert factored.observation() == keyed.observation()
    assert factored.result() == keyed.result()


@pytest.mark.parametrize("players", [2, 4])
def test_observations_decode_to_what_the_episode_offers(players):
    """A participant decoding what a referee sends holds the referee's choices, and history
    replays what each seat was sent."""
    episode = _episode(7, players)
    catalog = episode.catalog
    sent = []
    row = bytearray(OBSERVATION_BYTES)
    while not episode.is_terminal():
        observers = [*range(players), None]
        seen = [episode.observation(observer) for observer in observers]
        for observer, observation in zip(observers, seen, strict=True):
            assert observation.observer == observer
            assert Observation.from_bytes(catalog, observation.to_bytes()) == observation
            assert Observation.from_json(catalog, observation.to_json()) == observation
            episode.write_observation(row, observer)
            assert bytes(row) == observation.to_bytes()
        acting = Observation.from_bytes(catalog, seen[episode.current_player()].to_bytes())
        assert acting.acting and acting.choices() == episode.choices()
        assert acting.choice_table() == episode.choice_table()
        assert acting.action_space() == episode.action_space()
        with pytest.raises(ValueError, match="acting seat"):
            seen[-1].choices()
        sent.append(seen)
        keys = episode.choices()
        blind = [key for key in keys if key.startswith("main|reserve_blind|")]
        episode.select(blind[0] if blind and episode.game_ply() % 3 == 0
                       else keys[episode.decision_seed() % len(keys)])
    assert episode.decided() == len(sent)
    for index, seen in enumerate(sent):
        assert [episode.decided_observation(index, observer) for observer in [*range(players), None]] == seen
    assert episode.decided_key(0) in sent[0][0].choices()


def test_decoding_rejects_knowledge_the_observer_cannot_hold() -> None:
    episode = _episode(13)
    owner = None
    while owner is None:
        blind = [key for key in episode.choices() if key.startswith("main|reserve_blind|")]
        actor = episode.current_player()
        episode.select(blind[0] if blind else episode.choices()[0])
        if blind and not episode.is_terminal() and episode.current_player() != actor:
            owner = actor
    observer_at = OBSERVATION_DTYPE["offsets"][OBSERVATION_DTYPE["names"].index("observer")]
    leaked = bytearray(episode.observation(owner).to_bytes())
    for impostor in (1 - owner, ABSENT):
        leaked[observer_at] = impostor
        with pytest.raises(ValueError, match="observer's knowledge"):
            Observation.from_bytes(episode.catalog, bytes(leaked))
    with pytest.raises(ValueError, match="bytes"):
        Observation.from_bytes(episode.catalog, bytes(leaked[:-1]))


def test_observation_dtype_describes_the_bytes() -> None:
    episode = _episode(19, 3)
    for _ in range(30):
        episode.select_index(episode.decision_seed() % episode.choice_count())
    observation = episode.observation(1)
    data = observation.to_bytes()
    state = json.loads(observation.to_json())
    fields = dict(zip(OBSERVATION_DTYPE["names"], zip(OBSERVATION_DTYPE["offsets"],
                                                      OBSERVATION_DTYPE["formats"]), strict=True))
    assert OBSERVATION_DTYPE["itemsize"] == len(data) == OBSERVATION_BYTES

    def read(name: str) -> list[int]:
        offset, form = fields[name]
        shape, _, scalar = form.rpartition(")")
        count = 1
        for extent in filter(None, shape.strip("(").split(",")):
            count *= int(extent)
        return list(struct.unpack_from(f"<{count}{ {'u1': 'B', '<u2': 'H', '<u4': 'I'}[scalar] }", data, offset))

    players = state["players"]
    assert read("observer") == [1] and read("player_count") == [3]
    assert read("game_ply") == [state["game_ply"]] and read("max_game_plies") == [state["max_game_plies"]]
    assert read("market_card_ids") == [ABSENT if card is None else card for card in state["market_card_ids"]]
    assert read("tokens")[:18] == [count for player in players for count in player["tokens"]]
    assert read("prestige")[:3] == [player["prestige"] for player in players]
    assert read("reserve_card_id")[:9] == [
        ABSENT if reserve is None or reserve["card_id"] is None else reserve["card_id"]
        for player in players for reserve in player["reserves"]
    ]
    bits = read("unknown_card_bits")
    assert [card for card in range(96) if bits[card // 8] >> (card % 8) & 1] == state["unknown_card_ids"]


def _decide(referee: Referee, now_ms: float) -> None:
    episode = referee.episode
    keys = episode.choices()
    key = keys[episode.decision_seed() % len(keys)]
    assert referee.submit(episode.current_player(), referee.decision(), key, now_ms) is None


def test_records_restore_every_position_for_spectators() -> None:
    catalog = Catalog.standard()
    referee = Referee(catalog, 3, MAX_GAME_PLIES, derive64(29, "setup"), derive64(29, "episode"),
                      TimeControl(60_000, 2_000))
    referee.run(0.0)
    now = 0.0
    while referee.decision() < 12:
        now += 250.0
        _decide(referee, now)
    pending = Referee.restore(catalog, referee.record(now + 40.0))
    assert not pending.running() and pending.result() is None
    assert pending.episode.observation() == referee.episode.observation()
    assert pending.clock.remaining_ms(1, now + 40.0) == referee.clock.remaining_ms(1, now + 40.0)
    while not referee.finished():
        now += 7.0
        _decide(referee, now)
    record = referee.record()
    replayed = Referee.restore(catalog, record)
    assert replayed.record() == record and replayed.result() == referee.result()
    assert [replayed.episode.decided_observation(index) for index in range(replayed.decision())] == [
        referee.episode.decided_observation(index) for index in range(referee.decision())]
    final = replayed.episode.observation()
    assert final.finished and final == referee.episode.observation()
    tampered = json.loads(record)
    tampered["decisions"][0] = "main|pass_forced|d=0,0,0,0,0,0|p=0,0,0,0,0,0|z=none"
    with pytest.raises(ValueError, match="not legal"):
        Referee.restore(catalog, json.dumps(tampered))


def test_timeouts_eliminate_and_the_caller_decides_what_follows() -> None:
    """A late key is refused and its seat eliminated; keys submitted for that seat keep the game
    going until it is ended on its standings, where eliminated seats place last."""
    catalog = Catalog.standard()
    referee = Referee(catalog, 3, MAX_GAME_PLIES, 23, 24, TimeControl(100))
    referee.run(0.0)
    late = referee.episode.current_player()
    key = referee.episode.choices()[0]
    assert referee.submit(late, 0, key, 100.0) == "timed_out"
    assert referee.eliminations() == ((late, "timeout", 0),)
    assert referee.submit(late, 0, key, 150.0) is None
    assert referee.overtime(0)
    referee.end(150.0)
    result = referee.result()
    assert result.reason == "ended" and result.eliminated == (late,)
    assert result.placements[late] == 3
    assert referee.submit(late, referee.decision(), key, 200.0) == "finished"
    assert Referee.restore(catalog, referee.record()).result() == result

    practice = Referee(catalog, 2, MAX_GAME_PLIES, 23, 24, TimeControl(100, 0, "flag"))
    practice.run(0.0)
    assert practice.submit(practice.episode.current_player(), 0, practice.episode.choices()[0], 5_000.0) is None
    assert practice.overtime(0) and practice.eliminations() == ()
    with pytest.raises(ValueError):
        TimeControl(0, 0)


def test_catalog_identity_ignores_object_order_but_setup_requires_a_full_market(tmp_path):
    payload = json.loads(STANDARD_CATALOG.read_text())
    path = tmp_path / "catalog.json"
    path.write_text(json.dumps(dict(reversed(payload.items()))))
    assert Catalog(path).payload_sha256 == Catalog.standard().payload_sha256
    assert Catalog.from_json(path.read_text()).payload_sha256 == Catalog.standard().payload_sha256
    for card in payload["cards"]:
        card[1] = 1
    path.write_text(json.dumps(payload))
    with pytest.raises(ValueError, match="too few cards"):
        Episode(Catalog(path), 2, 100, 1, 2)
