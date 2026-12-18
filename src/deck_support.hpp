#pragma once

#include "splendor/state.hpp"

namespace splendor::detail {
// Physical decks supporting a blind reservation: bit zero is tier one.
unsigned nonempty_decks(const State& state, const Catalog& catalog);
bool tier_deck_nonempty(const State& state, const Catalog& catalog, std::uint8_t tier);
// No vacant market slot while its tier's deck holds a card.
ValidationResult validate_resolved_refills(const State& state, const Catalog& catalog);
}
