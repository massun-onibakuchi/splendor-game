---
title: Arena Boundary
description: What an arena referee and its remote participants share through the engine: observations, keys, decision numbers, adjudication and records.
date: 2026-12-18
status: active
tags: [specs, game, arena]
---

# Arena boundary

## Scope

An arena referee runs one [`TurnEpisode`](../../include/splendor/episode.hpp) per game
between participants in other processes, who decide with this engine. Local play yields
exactly the observations, choices and results a referee sends, so a participant tests
offline what it plays online. Transport, matchmaking, ratings and storage are the arena's;
[practical play](play.md) is not an arena host.

## Referee

- Draw setup and episode seeds secretly per game; publish them only in the finished
  [record](game-engine.md#records).
- Send each seat only its [observations](observations.md#observation-encoding) and
  spectators only public ones, numbered by the pending decision `decided()`. During play
  never send `world()`, seeds or decision seeds.
- Accept a key only for the current decision number and validate it before mutation; keys
  recur across decisions and never name one alone. Indexes never cross the boundary.
- Adjudicate timeouts with the native clock before accepting a key. Ratings read
  `match_placements`, or `match_utilities` for win shares.
- History is each decided decision's observation and key, as every seat and the public
  knew it (`decided_world`).

## Participants

Before play, check the referee's game, staged-action, observation and seed contracts and
catalog digest against the engine's. Decode observations with the engine: the acting seat's
yields the referee's legal choices, choice columns and action space in order. Submit one of
its keys.
