#include "splendor/action_tree.hpp"

#include "action_intents.hpp"

namespace splendor {

std::string_view action_family_name(const ActionFamily family) {
    switch (family) {
        case ActionFamily::Take: return "take";
        case ActionFamily::Reserve: return "reserve";
        case ActionFamily::Buy: return "buy";
        case ActionFamily::Pass: return "pass";
        case ActionFamily::Cleanup: return "cleanup";
    }
    return {};
}

void action_tree(const std::span<const TurnChoice> choices, std::vector<ActionNode>& nodes) {
    detail::ActionIntents intents(choices.size());
    nodes.clear();
    nodes.reserve(choices.size());
    for (const TurnChoice choice : choices) nodes.push_back(intents.next(choice));
}

std::vector<ActionNode> action_tree(const std::span<const TurnChoice> choices) {
    std::vector<ActionNode> nodes;
    action_tree(choices, nodes);
    return nodes;
}

}  // namespace splendor
