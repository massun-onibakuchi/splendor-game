#pragma once

#include "splendor/state.hpp"

#include <algorithm>
#include <array>
#include <vector>

namespace splendor::detail {

// A maximum-colour payment spends the least possible gold. Every other payment
// substitutes some of the remaining gold for those coloured tokens, and each
// substitution vector describes exactly one payment.
using Payment = std::array<std::uint8_t, kTokenColorCount>;

template <typename Emit>
void visit_substitutions(Payment& payment, std::size_t color, const int spare, const Emit& emit) {
    constexpr auto gold = static_cast<std::size_t>(Color::Gold);
    while (color < kGemColorCount && payment[color] == 0) ++color;
    if (spare == 0 || color == kGemColorCount) {
        emit(payment);
        return;
    }
    const auto full = payment[color];
    const auto mandatory = payment[gold];
    // Ascending coloured payment order, as in the serialized key.
    for (int replace = std::min<int>(full, spare); replace >= 0; --replace) {
        payment[color] = static_cast<std::uint8_t>(full - replace);
        payment[gold] = static_cast<std::uint8_t>(mandatory + replace);
        visit_substitutions(payment, color + 1, spare - replace, emit);
    }
}

template <typename Emit>
void for_each_payment(const PlayerState& player, const Card& card, const Emit& emit) {
    constexpr auto gold = static_cast<std::size_t>(Color::Gold);
    Payment payment{};
    int mandatory = 0;
    for (std::size_t color = 0; color < kGemColorCount; ++color) {
        const int need = std::max(0, static_cast<int>(card.cost[color]) - player.bonuses[color]);
        payment[color] = static_cast<std::uint8_t>(std::min<int>(need, player.tokens[color]));
        mandatory += need - payment[color];
    }
    const int spare = player.tokens[gold] - mandatory;
    if (spare < 0) return;
    payment[gold] = static_cast<std::uint8_t>(mandatory);
    if (spare == 0) emit(payment);
    else visit_substitutions(payment, 0, spare, emit);
}

inline void payment_variants(const PlayerState& player, const Card& card, std::vector<Payment>& out) {
    out.clear();
    for_each_payment(player, card, [&](const Payment& payment) { out.push_back(payment); });
}

}  // namespace splendor::detail
