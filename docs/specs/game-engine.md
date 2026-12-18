---
title: Game Engine
description: Independent native Splendor execution, legal-choice surfaces, records, clocks and match adjudication.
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
[observations](observations.md#observation-encoding) and [records](#records). Renderings
are presentation.

Version each seat count's rules and the staged surface on behavior changes
([contracts.hpp](../../include/splendor/contracts.hpp)). Catalogs follow the standard
shape, from a file or text; identity is declared contract plus canonical SHA-256, pinned
by digest. Seeds depend on `SPLENDOR_GAME_SEED_NAMESPACE`; match the build tag of
published seeds.

## Game execution

Recorded and trusted execution agree given seeds and choices.
[`TurnEpisode`](../../include/splendor/episode.hpp) borrows an immutable catalog, resolves
chance and forced choices, and records typed steps without formatting. `view`,
`decided_view` and `decided_world` expose current and historical knowledge; `world`,
decided worlds and seeds are not agent input. The pending decision is number `decided()`.
Current views and choice references expire at selection. Select by index or validate
untrusted keys before mutation.

[`TraceReplay`](../../include/splendor/replay.hpp) requires exactly the generated
`RecordedStep` sequence. Regenerate descriptions and indexes. Public boundaries validate;
`splendor/detail/` takes only engine decisions and their legal choices, reusing buffers
without rescanning or formatting.

## Records

A [`splendor-game-record-v1`](../../include/splendor/record.hpp) record is a game: its
rules, staged-surface, seed and catalog identities, ply cap, seeds and exposed decisions'
keys, with its `MatchResult` once decided. Replay accepts only this build's identities and
legal keys, regenerates every position, and requires the replayed result or a timeout of
the pending actor. Clocks, names and reports belong to hosts, keyed by decision number.

## Granularity-neutral choices

[Action trees](staged-actions.md#action-tree), `Episode.action_space()` and
`Episode.choice_table()` group the same key-ordered leaves. Prefix selection never
advances play. `ActionSpace` exposes legal paths; `ChoiceColumns` exposes typed
per-leaf buffers and absent-field sentinels, not Python objects per choice.
Whole-turn planning composes staged transitions; cleanup is chosen after the draw.

## Match clock and result

[`GameClock`](../../include/splendor/clock.hpp) charges `run`/`stop` segments in host
monotonic milliseconds, not pauses or pondering. MAIN and CLEANUP share ply and
cumulative use; `record` restores stopped use without double charging. Banks charge
once per completed turn, never increment, and always forfeit. Turn allowances flag
or forfeit; renewal at a stopped decision sets the deadline to used time plus allowance.

Adjudicate expiry without mutation before accepting a move; freeze finished games.
Timeout never overrides a finished episode: only the timed-out seat loses.
`MatchResult` and result utilities follow the [outcome law](staged-actions.md#game-rules);
`match_result_json` is its one JSON form. `match_placements` ranks seats for ratings:
equal seats share a place, cap-only termination ties all, and a timed-out seat finishes
last. Agent time budgets do not adjudicate matches.

## Performance

The [playout benchmark](../../benchmarks/playout_benchmark.cpp) compares staged and
recorded execution; its seeded checksum detects changes in play.

## Seat counts

`State::player_count` selects the seated prefix of the common native layout and drives
seat arithmetic. Consumers reject unsupported counts at their own boundary.
