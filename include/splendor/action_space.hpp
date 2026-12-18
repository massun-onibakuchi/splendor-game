#pragma once

#include "splendor/choice_columns.hpp"

namespace splendor {

// Decision factors; selecting a prefix never changes the game.
enum class ActionKind : std::uint8_t { TakeCoin, Reserve, Buy, Pay, Return, TakeNoble, Pass, EndTurn };
std::string_view action_kind_name(ActionKind kind);
inline constexpr std::uint16_t kNoAction = 0xFFFF;

// First-appearance prefix tree, one leaf per choice. Absent parent/choice: kNoAction.
// Six token counts per row. Blind reserves name only a tier.
struct ActionSpace {
    std::vector<ActionKind> kind;
    std::vector<std::uint16_t> parent;
    std::vector<std::uint16_t> choice;
    std::vector<std::uint8_t> tokens;
    std::vector<std::uint16_t> card;
    std::vector<std::uint8_t> tier;
    std::vector<std::uint8_t> noble_slot;
};

// Input: one decision in key order. Reuses buffers.
void write_action_space(std::span<const TurnChoice> choices, ActionSpace& out);

}  // namespace splendor
