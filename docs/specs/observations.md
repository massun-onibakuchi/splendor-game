---
title: Observations and Seat Knowledge
description: One state type with seat knowledge, the observation map, the view boundary, and noninterference across hidden worlds.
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

## Noninterference

Hidden-only differences yield identical observations, choices, keys and derived
agent outputs. Sample concealed identities jointly without replacement across seats.
[Play](play.md#perspective-and-hidden-cards) governs report disclosure.
