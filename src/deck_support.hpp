#pragma once

#include "splendor/state.hpp"

namespace splendor::detail {
// Physical decks supporting a blind reservation: bit zero is tier one.
unsigned nonempty_decks(const State& state, const Catalog& catalog);
}
