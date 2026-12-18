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
rendering for human play on a local board or in the browser. Python and WebAssembly supply
clocks, run jobs, persist logs and serve boards. The Python driver and its loopback server
are a local development host; arena referees use the engine itself ([arena](arena.md)).
Python depends only on `splendor_game` and the standard library.

## Seats and agents

Two to four seats, starting at 0. Hosts offer rules/caps per count and actors with supported
counts, stable archive identities and unique seat labels. The request and log schemas
live with `Match`. [Agents](../../python/splendor_play/agents.py) warm before timing
and receive read-only game and clock views.

One current job may publish/select: a move for the actor, a ponder for the next eligible
agent during human play (latest report logged with the move), or display-only review
by the reviewed actor or first agent. Pause cancels jobs and drops selections.
Humans submit revision-bound keys; agents submit job-bound indexes. Validate before
moving and adjudicate expiry first. Composition and undo remain client-local.

## Clocks

[Native clock](game-engine.md#match-clock-and-result). Fixed time renews at each
exposed decision; new games use equal allowances, restored games keep logged ones.
Humans flag or forfeit; agent search uses its timer. Banks forfeit. Forced steps and
pondering are free. Pausing or restarting never refunds cumulative use. Close and
replacement adjudicate expiry before archiving.

## Perspective and hidden cards

Render every board, snapshot and export for one seat (default first human, else 0).
Only the acting human's perspective receives choices. Until finish, other seats see
concealed reports only as `{kind, seat, concealed: true}`; think time is accepted.
Disabled analysis is omitted from live state and exports; enabling it marks human
games assisted. Archives retain full reports.

## Match

Derive setup/episode from the uint64 seed via `match-setup`/`match-episode`.
Review never rewinds play: setup is position 0; only chosen moves advance positions.

## Log `splendor-match-log-v1`

JSON is authoritative under `MatchHost::log_contract`; text is derived. The native
schema binds setup, conditions, steps and result; `pending_elapsed_ms` is cumulative
or null at termination. Replay verifies regenerated game facts, not presentation;
then adopt clock and report evidence.

## Archive and restart

Atomically persist full logs at start and each move, pause, resume, finish or close.
Omit unstarted matches. Archive summaries separate ordinary human/agent results;
count repeated identities once, winning only if one wins and no human does.

Restart requires matching contract, cap and offered identities, exact replay, and a
reproduced terminal or clock result. Restore pending time no earlier than the last
decision. Unfinished games reopen paused; finished games reopen for review. Serialize
replacement: close and join old work before reading archives or starting its successor.

## Server

[IPv4 loopback](../../python/splendor_play/server.py) serves only allowlisted board
files and the JSON API (`seat` sets perspective). Reject foreign Host/Origin and
non-JSON mutations.
