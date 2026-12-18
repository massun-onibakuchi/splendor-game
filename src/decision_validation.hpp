#pragma once

#include "splendor/turn.hpp"

namespace splendor::detail {
// Every decision invariant except which concealed identities its knowledge carries. A finished
// game's final position passes only when `allow_terminal`.
ValidationResult validate_decision_state(
    const Decision& decision,
    std::uint32_t max_game_plies,
    const Catalog& catalog,
    bool allow_terminal = false);
}
