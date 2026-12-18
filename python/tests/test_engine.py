"""The Python engine surface: columnar choices agree with the rendered ones, index
selection plays the same game as key selection, and an episode owns its catalog."""

from __future__ import annotations

import gc
import json

import pytest

from splendor_game import (
    ACTION_KINDS, NO_ACTION, STANDARD_CATALOG,
    ACTION_FAMILIES, NO_CARD, NO_FIELD, PHASES, PRIMARY_FAMILIES, Catalog, Episode, derive64,
)

MAX_GAME_PLIES = 160


def _episode(seed: int) -> Episode:
    return Episode(
        Catalog.standard(), 2, MAX_GAME_PLIES, derive64(seed, "setup"), derive64(seed, "episode")
    )


def _field(value: int, absent: int = NO_FIELD) -> int | None:
    return None if value == absent else value


def test_the_choice_table_is_the_rendered_choices_column_by_column() -> None:
    episode = _episode(3)
    decisions = 0
    while not episode.is_terminal():
        table = {name: column.tolist() for name, column in episode.choice_table().items()}
        details = json.loads(episode.choice_details())
        assert len(details) == episode.choice_count() == len(table["phase"])
        for row, choice in enumerate(details):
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
        # One intent never spans two families.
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
        assert by_index.observe(0) == by_key.observe(0)
    assert by_key.is_terminal()
    assert by_index.terminal() == by_key.terminal()
    # A finished episode has no decision: no keys, and no table to stage.
    assert by_index.choices() == ()
    with pytest.raises(ValueError, match="finished episode"):
        by_index.choice_table()
    with pytest.raises(ValueError, match="finished episode"):
        by_index.action_space()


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
        assert factored.observe(0) == keyed.observe(0)
    assert factored.terminal() == keyed.terminal()


def test_catalog_identity_ignores_object_order_but_setup_requires_a_full_market(tmp_path):
    payload = json.loads(STANDARD_CATALOG.read_text())
    path = tmp_path / "catalog.json"
    path.write_text(json.dumps(dict(reversed(payload.items()))))
    assert Catalog(path).payload_sha256 == Catalog.standard().payload_sha256
    for card in payload["cards"]:
        card[1] = 1
    path.write_text(json.dumps(payload))
    with pytest.raises(ValueError, match="too few cards"):
        Episode(Catalog(path), 2, 100, 1, 2)
