---
title: Game Engine
description: Independent native Splendor execution, module boundaries, legal-choice surfaces, the referee, Fischer clocks and placements.
date: 2026-11-14
status: active
tags: [specs, game, architecture]
---

# Game engine

## Dependency boundary

`splendor::game` is C++20, independent of Python, hosts and AI code. `SplendorGame`
exports `splendor::game`, `splendor::play` and `SplendorGame_CATALOG`; subdirectory
consumers use `SPLENDOR_GAME_CATALOG`. Share the engine's JSON and SHA-256 and
`splendor::play`'s host and renderer; do not duplicate them.

The Python distribution has no external runtime dependencies. `splendor_game` binds
`splendor::game` alone, the SDK of referees and participants; `splendor_play` adds the
host. Native consumers `cimport splendor_game.engine` and link the library at
`NATIVE_PREFIX`; never bridge native game values through Python objects or JSON within a
process. Across processes, game knowledge travels only as
[observations](observations.md#observation-encoding) and [records](arena.md#records).
Renderings are presentation.

`ctest` runs [`module_boundaries`](../../cmake/check_boundaries.cmake): the engine includes
only itself and never `splendor/play`; the host includes only the engine and takes its clock
from a `Referee`; `splendor_game` never imports `splendor_play`.

Version each seat count's rules and the staged surface on behavior changes
([contracts.hpp](../../include/splendor/contracts.hpp)). Catalogs follow the standard
shape, from a file or text; identity is declared contract plus canonical SHA-256, pinned
by digest. Seeds depend on `SPLENDOR_GAME_SEED_NAMESPACE`; match the build tag of
published seeds.

## Game execution

Recorded and trusted execution agree given seeds and choices.
[`TurnEpisode`](../../include/splendor/episode.hpp) borrows an immutable catalog, resolves
chance and forced choices, and traces typed steps without formatting. `view`,
`decided_view` and `decided_world` expose current and historical knowledge; `world`,
decided worlds and seeds are not agent input. The pending decision is number `decided()`.
Current views and choice references expire at selection. Select by index or validate
untrusted keys before mutation. Public boundaries validate; `splendor/detail/` takes only
engine decisions and their legal choices, reusing buffers without rescanning or formatting.

## Refereed games

[`Referee`](../../include/splendor/referee.hpp) is the one implementation of a refereed game:
an episode, its optional Fischer clock, decision numbers, eliminations, the end of play and the
record ([arena](arena.md)). Hosts compose it and present its traced steps; they keep no clock
or record of their own.

## Clock and placements

[`GameClock`](../../include/splendor/clock.hpp) keeps [Fischer time](arena.md#time) in host
monotonic milliseconds and charges `run`/`stop` segments, not pauses or pondering. `record`
restores a turn's recorded use without double charging, so a restored clock matches the live
one. Clocks report expiry; the referee adjudicates it before accepting a key and never after a
game ends.

[`match_result`](../../include/splendor/match.hpp) holds a refereed game's final standings and
eliminations, and `match_result_json` is its one JSON form. `match_placements` is the
[finishing order](arena.md#eliminations-and-the-end-of-play) ratings read. The outcome law's
`TerminalFacts`, winners and utilities stay the rules' result for training.

## Granularity-neutral choices

[Action trees](staged-actions.md#action-tree), `Episode.action_space()` and
`Episode.choice_table()` group the same key-ordered leaves. Prefix selection never
advances play. `ActionSpace` exposes legal paths; `ChoiceColumns` exposes typed
per-leaf buffers and absent-field sentinels, not Python objects per choice.
Whole-turn planning composes staged transitions; cleanup is chosen after the draw.

## Performance

The [playout benchmark](../../benchmarks/playout_benchmark.cpp) compares staged and
recorded execution; its seeded checksum detects changes in play.

## Seat counts

`State::player_count` selects the seated prefix of the common native layout and drives
seat arithmetic. Consumers reject unsupported counts at their own boundary.
