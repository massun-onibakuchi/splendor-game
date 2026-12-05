#pragma once

#include "splendor/state.hpp"

namespace splendor::detail {
// Physical decks supporting a blind reservation: bit zero is tier one.
unsigned nonempty_decks(const State& state, const Catalog& catalog);
// Whether `tier` (1-3) still holds at least one card physically in its deck.
bool tier_deck_nonempty(const State& state, const Catalog& catalog, std::uint8_t tier);
}
