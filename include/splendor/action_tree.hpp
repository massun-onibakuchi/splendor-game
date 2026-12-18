#pragma once

#include "splendor/choice.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace splendor {

// Groups legal leaves by family, intent and parameter (docs/specs/staged-actions.md#action-tree).
enum class ActionFamily : std::uint8_t { Take, Reserve, Buy, Pass, Cleanup };
inline constexpr std::size_t kActionFamilyCount = 5;

std::string_view action_family_name(ActionFamily family);

// Dense intents follow first appearance within this decision. `null` marks empty gain.
struct ActionNode {
    ActionFamily family{};
    std::uint16_t intent{};
    bool null{};
    bool operator==(const ActionNode&) const = default;
};

// Writes nodes for key-ordered choices from one decision.
void action_tree(std::span<const TurnChoice> choices, std::vector<ActionNode>& nodes);
std::vector<ActionNode> action_tree(std::span<const TurnChoice> choices);

}  // namespace splendor
