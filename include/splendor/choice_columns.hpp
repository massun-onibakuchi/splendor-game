#pragma once

#include "splendor/action_tree.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace splendor {

// Key-ordered rows; absent fields use kNoChoiceField (cards: kNoChoiceCard).
// Token vectors are kTokenColorCount wide.
inline constexpr std::uint8_t kNoChoiceField = 0xFF;
inline constexpr std::uint16_t kNoChoiceCard = 0xFFFF;

struct ChoiceColumns {
    std::size_t rows{};
    std::vector<std::uint8_t> phase;
    std::vector<std::uint8_t> family;
    std::vector<std::uint16_t> intent;
    std::vector<std::uint8_t> null_take;
    // MAIN: tier 1–3; tier-major market slot 0–11; nobles eligible after the primary.
    std::vector<std::uint8_t> primary;
    std::vector<std::int8_t> token_delta;
    std::vector<std::uint8_t> payment;
    std::vector<std::uint8_t> tier;
    std::vector<std::uint8_t> market_slot;
    std::vector<std::uint8_t> reserve_slot;
    std::vector<std::uint16_t> card;
    std::vector<std::uint8_t> eligible_nobles;
    std::vector<std::uint8_t> returned;
    std::vector<std::uint8_t> noble_slot;
};

// Reuses `out`; input is one decision in choice order.
void write_choice_columns(std::span<const TurnChoice> choices, ChoiceColumns& out);

}  // namespace splendor
