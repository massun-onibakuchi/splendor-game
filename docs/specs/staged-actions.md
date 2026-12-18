---
title: Staged Actions
description: Turn phases, primary effects, legal choices, chance and keys.
date: 2026-11-14
status: active
tags:
  - specs
  - game
---

# Staged actions

## Scope

`splendor-staged-action-v1` covers 2–4 seats, from setup or a validated omniscient MAIN
state. [turn.hpp](../../include/splendor/turn.hpp) owns transitions.

## Game rules

Colors: `[white, blue, green, red, black, gold]`; costs/bonuses omit gold. Supply:
4/5/7 per gem for 2/3/4 seats, five gold. Setup shares deck and noble order across
seat counts and reveals `seats + 1` nobles.

- Take three distinct available gems (all if fewer), or two of a color with at least
  four in bank. Return overflow to ten; holding size never blocks a take.
- Reserve an occupied slot or nonempty deck with fewer than three reserves; take gold
  if available. Blind identities are private until purchase.
- After bonuses, choose any legal payment, including voluntary gold substitutions.
- At 15 prestige, finish the round with equal turns. Maximize prestige, then minimize
  purchased cards; ties share the win. Positive uint32 `max_game_plies` counts completed
  turns; cap-only ends have no winner. Equal-turn target termination takes precedence.
- Utility is `u_i = (N r_i - 1)/(N - 1)` for win share `r_i` among `N` seats;
  no winner gives all seats zero.

## Turn

`MAIN → primary → owed draw → joint CLEANUP → turn end`

- Take commits the net delta: `G` is a sub-multiset of a legal take `T`; return `R`
  outside `G`, gold allowed, with `|R| = max(0, held + |G| − 10)`. Partial gains
  must end at ten. Null gain requires ten held and some legal `T`. Platforms taking
  before discard can return `(T − G) + R`.
- Reservations commit available gold even if it causes overflow. Buys commit full
  payment. Pass exists only when nothing else does. MAIN exposes eligible nobles
  including carryover, but commits none and is independent of chance and cleanup.
- A draw atomically removes the card from unknowns and fills the vacated market slot
  or blind reserve. Empty tiers leave market holes. CLEANUP crosses complete returns
  with eligible nobles (use a single empty option for an absent obligation), then
  applies return, claim, adjudication and one actor transition.
- CLEANUP keeps the actor, allows up to 13 held (others ≤10) and an unrecorded target,
  and owes no draw. Singleton choices bypass policy, search and training records.
- Terminal facts ignore draws. If the only cleanup ends play, skip public refill
  but still resolve blind reservation. Discretionary cleanup follows the draw even
  if all options end play.
- Transitions trust valid decisions and their choices or engine outcomes. Validate
  external states and `decision_choices` inputs at entry.

## Primary effects

[`Primary`](../../include/splendor/primary.hpp) owns family fields. Buy carries payment;
take or reserve carries delta; unused fields are empty. Blind reserve names only tier;
reserved buy names the actor's slot and card.

```text
family "|d=" i8x6 "|p=" u8x6 "|z=" zone
       ["|t=" tier] ["|s=" slot] ["|o=" owner] ["|r=" reserve_slot] ["|c=" card]
```

Counts are comma-separated decimals; optional fields follow family and shown order.
Zones: `none` (take/pass), `market`, `deck` (blind reserve), `self_reserve`.

## Action tree

[`action_tree`](../../include/splendor/action_tree.hpp) groups existing leaves, not
decisions or keys. Local intents belong to one family; sum probabilities over leaves.

| Family | Intent | Parameter |
| --- | --- | --- |
| Take | Gain | Return |
| Reserve | Market card or tier with gold | — |
| Buy | Card | Payment |
| Pass | Forced pass | — |
| Cleanup | One intent per choice | — |

## Keys

`main|<primary key>` or `cleanup|d=w,b,g,r,k,gold|n=<slot or ->`.
`choice_key` defines ascending byte order. Reject keys outside the pending decision
before mutation. Keys align records, never trainable inputs; only the owner can
name a concealed buy. Field comparators must reproduce byte ordering.

## Chance and knowledge

`MainOutcome::outcome_card_ids` is uniform over tier unknowns: physical deck in a
world, marginal law including other concealed reserves in a view. Draw with the
episode seed, never an agent seed. MAIN has no preview; CLEANUP sees the realized
public refill or private reveal. [Observe](observations.md) for the current actor.

## Seat counts

Keep actor, observer and owner distinct. Use cyclic order and seat-indexed utilities;
never flip signs or assume two seats.
