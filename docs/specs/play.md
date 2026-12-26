---
title: Practical Play
description: One native match host for humans and agents on a local board or in the browser, its agent schedule, clocks, log, archive, restart and loopback server.
date: 2026-11-14
status: active
tags: [specs, game, play]
---

# Practical play

## Scope

[`splendor::play::Match`](../../include/splendor/play/match.hpp) owns match logic and
rendering for human play on a local board or in the browser, on top of one
[`Referee`](arena.md) per match. Python and WebAssembly supply time, run jobs, persist logs and
serve boards. The Python driver and its loopback server are a local development host, not an
arena. Python depends only on `splendor_game` and the standard library.

## Seats and agents

Two to four seats, starting at 0. Hosts offer rules/caps per count and actors with supported
counts, stable archive identities and unique seat labels. The request and log schemas
live with `Match`. [Agents](../../python/splendor_play/agents.py) warm before timing
and receive read-only game and clock views.

One current job may publish/select: a move for the actor, a ponder for the next eligible
agent during human play (latest report logged with the move), display-only review
by the reviewed actor or first agent, or a grade. Pause cancels jobs and drops selections.
Humans submit revision-bound keys; agents submit job-bound indexes. Validate before
moving and adjudicate expiry first. Composition and undo remain client-local.

Grading judges every decision made so far, in order, while paused or finished. One offered actor
is the analyst for all seats, seated or not; each job names the action key played and starts from
that decision's actor. Never grade the pending decision. Resuming play suspends grading; grades
already made stay valid, since decisions are append-only. Grades are recomputed, never logged.

## Clocks

The match's referee keeps [Fischer time](arena.md#time); the request's `time_control` is its
`TimeControl` JSON, shared by every seat. `flag` marks late decisions for practice. Under
`eliminate` this host ends the game when a seat runs out of time, which places that seat last.
Agent search keeps its own timer. Forced steps and pondering are free. Pausing stops the
referee's clock; pausing or restarting never refunds use. Close and replacement adjudicate time
before archiving.

## Perspective and hidden cards

Render every board, snapshot and export for one seat (default first human, else 0).
Only the acting human's perspective receives choices. Until finish, other seats see
concealed reports only as `{kind, seat, concealed: true}`; think time is accepted.
Disabled analysis is omitted from live state and exports; enabling it, or grading before the
finish, marks human games assisted. Archives retain full reports.

## Match

Derive setup/episode from the uint64 seed via `match-setup`/`match-episode`.
Review never rewinds play: setup is position 0; only chosen moves advance positions.

## Log `splendor-match-log-v2`

JSON is authoritative under `MatchHost::log_contract`; text is derived. A log is the referee's
[record](arena.md#records) with host facts (game id, start, match seed, seats, analysis
setting, conditions, pauses) and each decision's reports. Steps and boards are regenerated
presentation, never logged facts.

## Archive and restart

Atomically persist full logs at start and each move, pause, resume, finish or close.
Omit unstarted matches. Archive summaries separate ordinary human/agent results: finished,
unassisted and without eliminations. Count repeated identities once; first place is an agent's
win only if no human shares it.

Restart requires matching contracts, cap, match seed and offered identities, a record the
referee restores, and reports for each of its decisions. Unfinished games reopen paused;
finished games reopen for review. Serialize replacement: close and join old work before
reading archives or starting its successor.

## Server

[IPv4 loopback](../../python/splendor_play/server.py) serves only allowlisted board
files, the JSON API (`seat` sets perspective) and the composer's own POST routes. Reject foreign
Host/Origin and non-JSON mutations.
