---
title: Observations and Seat Knowledge
description: One state type with seat and public knowledge, the observation map and its encoding, the view boundary, and noninterference across hidden worlds.
date: 2026-11-14
status: active
tags: [specs, game, data]
---

# Observations and seat knowledge

## One state, knowledge in null identities

[`State`](../../include/splendor/state.hpp) has no observer field. A blind reserve is
private until purchase; null means unknown. Every card occupies one location.
Per tier, unknown cards comprise the physical deck plus unidentified reserves.
The environment and supplied starts are omniscient; draws use the episode seed.

## Observation

`observe` idempotently moves others' concealed identities into the ordered unknown
set. Missing own identities are an error. Agent boundaries take `PlayerView`;
acting consumers use `observe_actor`. Unprojected lvalues are borrowed; projections
and temporaries are owned.

`reveal` requires omniscience and exposes present identities, never future draws.
Actual-world reveals are training-only; search may reveal worlds it sampled itself.

`observe_public` moves every concealed identity, owners' included, to the unknowns: what
spectators know. Every seat's knowledge of a world projects to the same public state.

## Observation encoding `splendor-observation-v1`

An [`Observation`](../../include/splendor/observation.hpp) is a position, the pending decision
or a finished game's final position, as a seat or the public knows it, with its ply cap. A final
position is a MAIN state without choices; its last turn may leave the one market slot it vacated
unfilled. Its fixed-width bytes (`kObservationFields`, a numpy dtype in Python) and its JSON are
canonical: one encoding per observation. Decoding treats input as untrusted and accepts exactly a
valid position whose knowledge is its observer's. A decoded seat observation is that seat's
`PlayerView` and, for the actor, yields the episode's legal choices in key order.

## Noninterference

Hidden-only differences yield identical observations, choices, keys and derived
agent outputs. Sample concealed identities jointly without replacement across seats.
[Play](play.md#perspective-and-hidden-cards) governs report disclosure.
