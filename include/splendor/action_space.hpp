#pragma once

#include "splendor/choice_columns.hpp"

namespace splendor {

// Factors of one decision, not additional game phases. A policy starts at rows
// with no parent. A row either selects a legal choice by index or restricts the
// next selection to its child rows. No partial selection changes the game.
enum class ActionKind : std::uint8_t { TakeCoin, Reserve, Buy, Pay, Return, TakeNoble, Pass, EndTurn };
std::string_view action_kind_name(ActionKind kind);
inline constexpr std::uint16_t kNoAction = 0xFFFF;

// Columnar prefix tree in first-appearance order. Every legal choice occurs
// exactly once. Parent and choice use kNoAction when absent. Tokens are six
// unsigned counts per row, zero outside gains, reservation gold, payments and
// returns. Card IDs uniquely name targets in a decision; blind reserves name
// only a tier. Unused targets are kNoChoiceCard / kNoChoiceField.
struct ActionSpace {
    std::vector<ActionKind> kind;
    std::vector<std::uint16_t> parent;
    std::vector<std::uint16_t> choice;
    std::vector<std::uint8_t> tokens;
    std::vector<std::uint16_t> card;
    std::vector<std::uint8_t> tier;
    std::vector<std::uint8_t> noble_slot;
};

// MAIN: TakeCoin (including the null gain) [-> Return], Reserve, Buy -> Pay,
// or Pass. CLEANUP: Return [-> TakeNoble], TakeNoble, or a forced EndTurn.
// The input is one decision's legal choices in key order; buffers are reused.
void write_action_space(std::span<const TurnChoice> choices, ActionSpace& out);

}  // namespace splendor
