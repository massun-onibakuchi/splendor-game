#include "splendor/action_space.hpp"

#include "action_intents.hpp"

namespace splendor {

std::string_view action_kind_name(const ActionKind kind) {
    switch (kind) {
        case ActionKind::TakeCoin: return "take_coin";
        case ActionKind::Reserve: return "reserve";
        case ActionKind::Buy: return "buy";
        case ActionKind::Pay: return "pay";
        case ActionKind::Return: return "return";
        case ActionKind::TakeNoble: return "take_noble";
        case ActionKind::Pass: return "pass";
        case ActionKind::EndTurn: return "end_turn";
    }
    return {};
}

void write_action_space(const std::span<const TurnChoice> choices, ActionSpace& out) {
    using Tokens = std::array<std::uint8_t, kTokenColorCount>;
    detail::ActionIntents intents(choices.size());
    const auto reset = [&](auto& column, std::size_t width = 1) {
        column.clear();
        column.reserve(choices.size() * width);
    };
    reset(out.kind);
    reset(out.parent);
    reset(out.choice);
    reset(out.tokens, kTokenColorCount);
    reset(out.card);
    reset(out.tier);
    reset(out.noble_slot);

    const auto add = [&](ActionKind kind, std::uint16_t parent, std::uint16_t leaf,
                         const Tokens& tokens = {}, std::uint16_t card = kNoChoiceCard,
                         std::uint8_t tier = kNoChoiceField, std::uint8_t noble = kNoChoiceField) {
        if (out.kind.size() == kNoAction) throw std::length_error("too many action factors");
        const auto row = static_cast<std::uint16_t>(out.kind.size());
        out.kind.push_back(kind);
        out.parent.push_back(parent);
        out.choice.push_back(leaf);
        out.tokens.insert(out.tokens.end(), tokens.begin(), tokens.end());
        out.card.push_back(card);
        out.tier.push_back(tier);
        out.noble_slot.push_back(noble);
        return row;
    };

    // One row per MAIN intent. First appearances are dense even when payments
    // interleave. CLEANUP keys instead run in contiguous blocks by return.
    constexpr auto max_targets = 2 * kMarketSlotCount + kTierCount + kReserveSlotsPerPlayer;
    constexpr auto max_gains = (1U << kGemColorCount) + kGemColorCount;
    std::array<std::uint16_t, max_targets + max_gains> roots;
    std::size_t seen = 0;
    std::uint16_t last_return = kNoAction;
    for (std::size_t i = 0; i < choices.size(); ++i) {
        const auto leaf = static_cast<std::uint16_t>(i);
        const TurnChoice choice = choices[i];
        if (choice.is_cleanup()) {
            const auto returned = choice.returned();
            const auto noble = choice.noble_slot();
            if (returned != Tokens{}) {
                if (!i || returned != choices[i - 1].returned()) {
                    last_return = add(ActionKind::Return, kNoAction, noble ? kNoAction : leaf, returned);
                }
            } else if (!noble) {
                add(ActionKind::EndTurn, kNoAction, leaf);
            }
            if (noble) add(ActionKind::TakeNoble, last_return, leaf, {}, kNoChoiceCard, kNoChoiceField, *noble);
            continue;
        }

        const auto [family, intent, null_take] = intents.next(choice);
        const bool fresh = intent == seen;
        if (fresh) ++seen;
        if (family == ActionFamily::Take) {
            Tokens gain{}, give{};
            const auto delta = choice.token_delta();
            for (std::size_t c = 0; c < delta.size(); ++c) {
                if (delta[c] > 0) gain[c] = delta[c];
                if (delta[c] < 0) give[c] = -delta[c];
            }
            // For a fixed hand, the gain fixes how many tokens must be returned.
            const bool overflow = give != Tokens{};
            if (fresh) roots[intent] = add(ActionKind::TakeCoin, kNoAction, overflow ? kNoAction : leaf, gain);
            if (overflow) add(ActionKind::Return, roots[intent], leaf, give);
        } else if (family == ActionFamily::Buy) {
            if (fresh) roots[intent] = add(ActionKind::Buy, kNoAction, kNoAction, {},
                                           *choice.target_card_id(), *choice.source_tier());
            add(ActionKind::Pay, roots[intent], leaf, choice.payment());
        } else if (family == ActionFamily::Reserve) {
            Tokens gold{};
            gold.back() = choice.token_delta(static_cast<std::size_t>(Color::Gold));
            add(ActionKind::Reserve, kNoAction, leaf, gold,
                choice.target_card_id().value_or(kNoChoiceCard), *choice.source_tier());
        } else {
            add(ActionKind::Pass, kNoAction, leaf);
        }
    }
}

}  // namespace splendor
