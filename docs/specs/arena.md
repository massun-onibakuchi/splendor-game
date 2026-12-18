---
title: Arena Boundary
description: The referee an arena runs per game and what it shares with participants and spectators: decisions, Fischer time, eliminations, placements and records.
date: 2026-12-18
status: active
tags: [specs, game, arena]
---

# Arena boundary

## Scope

An arena runs one [`Referee`](../../include/splendor/referee.hpp) per game between participants
in other processes, who decide with this engine. The referee alone keeps a refereed game's
decision numbers, time, eliminations, end, placements and record. The arena keeps what the engine
does not decide: transport, identities and permissions, matchmaking, ratings, storage, and what an
elimination means for further play. Local play yields exactly the observations, choices and
results a referee sends, so a participant tests offline what it plays online.
[Practical play](play.md) is a local host built on the same referee.

## Referee

- Draw setup and episode seeds secretly per game; publish them only in the finished record.
- Send each seat only its [observations](observations.md#observation-encoding) and spectators
  only public ones, numbered by the pending decision `decision()`; a finished game's final
  position is an observation too. During play never send `world()` or seeds.
- `submit(seat, decision, key, now)` adjudicates time first, then accepts a key only for the
  pending decision's number and actor; keys recur across decisions and never name one alone.
  A refusal (`finished`, `stopped`, `timed_out`, `stale_decision`, `not_actor`, `illegal_key`)
  changes nothing. Indexes never cross the boundary.
- The referee checks the game, not identities: which participant may submit for a seat is the
  arena's call.

## Time

[`TimeControl`](../../include/splendor/clock.hpp) is Fischer time: each seat's bank starts at
`initial_ms` and gains `increment_ms` when its turn starts. MAIN and CLEANUP of one ply are one
turn; forced steps cost nothing. A turn pays its whole-millisecond use when the next turn starts.
Under `eliminate`, a pending actor whose time has run out is eliminated before any key counts;
under `flag`, its late decision is only marked overtime. A game without a time control is untimed.

## Eliminations and the end of play

- A seat leaves play by timeout or by `forfeit` at the arena's call (resignation, lost
  connection, disqualification). An elimination is a match fact; the game itself goes on. The
  eliminated seat's later decisions arrive through `submit` like any other, for instance from the
  arena's automatic player, or the arena calls `end`. The engine prescribes neither.
- Play ends at a terminal position, the target score with equal turns or the ply cap, or when the
  arena calls `end`, on the current standings.
- `match_placements` ranks seats for ratings: seats never eliminated first, later eliminations
  ahead of earlier ones. A target finish ranks the seats still playing by more prestige, then fewer
  purchased cards. The ply cap or the arena's `end` leaves them sharing a place: an unfinished game
  is a draw, as Floodgate scores its move limit. Seats equal on all counts share a place. Ratings
  read placements; training reads the outcome law's winners and utilities
  ([staged actions](staged-actions.md#game-rules)), which likewise name no winner at the ply cap.

## Records

A `splendor-game-record-v1` record is the refereed game: its rules, staged-surface, seed and
catalog identities, ply cap, seeds and time control; every decision's key and charged time; every
elimination with its cause and decision number, and the pending actor's time then; the pending
decision's time; and the result once finished. `Referee::restore` replays a record and accepts
only this build's identities, legal keys, decisions in time for seats still in play, timeouts at
or past their deadlines and the replayed result; it stops at the pending decision or stays
finished. Names, reports and analysis belong to hosts, keyed by decision number.

## Participants

Before play, check the referee's game, staged-action, observation and seed contracts and catalog
digest against the engine's. Decode observations with the engine: the acting seat's yields the
referee's legal choices, choice columns and action space in order. Submit one of its keys.
