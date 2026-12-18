#include "splendor/choice_columns.hpp"

#include "action_intents.hpp"

#include <algorithm>

namespace splendor {
namespace {

std::uint8_t field(const std::optional<std::uint8_t>& value) {
    return value.value_or(kNoChoiceField);
}

}  // namespace

void write_choice_columns(const std::span<const TurnChoice> choices, ChoiceColumns& out) {
    const std::size_t rows = choices.size();
    out.rows = rows;
    detail::ActionIntents intents(rows);
    out.phase.resize(rows);
    out.family.resize(rows);
    out.intent.resize(rows);
    out.null_take.resize(rows);
    out.primary.assign(rows, kNoChoiceField);
    out.token_delta.assign(rows * kTokenColorCount, 0);
    out.payment.assign(rows * kTokenColorCount, 0);
    out.tier.assign(rows, kNoChoiceField);
    out.market_slot.assign(rows, kNoChoiceField);
    out.reserve_slot.assign(rows, kNoChoiceField);
    out.card.assign(rows, kNoChoiceCard);
    out.eligible_nobles.assign(rows, 0);
    out.returned.assign(rows * kTokenColorCount, 0);
    out.noble_slot.assign(rows, kNoChoiceField);
    for (std::size_t row = 0; row < rows; ++row) {
        const TurnChoice choice = choices[row];
        out.phase[row] = static_cast<std::uint8_t>(choice.phase());
        const ActionNode node = intents.next(choice);
        out.family[row] = static_cast<std::uint8_t>(node.family);
        out.intent[row] = node.intent;
        out.null_take[row] = node.null;
        const std::size_t wide = row * kTokenColorCount;
        if (choice.is_cleanup()) {
            const auto returned = choice.returned();
            std::copy(returned.begin(), returned.end(), out.returned.begin() + wide);
            out.noble_slot[row] = field(choice.noble_slot());
            continue;
        }
        out.primary[row] = static_cast<std::uint8_t>(choice.family());
        const auto delta = choice.token_delta();
        const auto pay = choice.payment();
        std::copy(delta.begin(), delta.end(), out.token_delta.begin() + wide);
        std::copy(pay.begin(), pay.end(), out.payment.begin() + wide);
        const auto tier = choice.source_tier();
        const auto slot = choice.source_slot();
        out.tier[row] = field(tier);
        if (tier && slot) {
            out.market_slot[row] = static_cast<std::uint8_t>(detail::market_index(*tier, *slot));
        }
        out.reserve_slot[row] = field(choice.reserve_slot());
        const auto card = choice.target_card_id();
        out.card[row] = card ? *card : kNoChoiceCard;
        out.eligible_nobles[row] = choice.eligible_nobles();
    }
}

}  // namespace splendor
