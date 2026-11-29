#pragma once

#include "splendor/detail/gem_lanes.hpp"
#include "splendor/state.hpp"

#include <array>
#include <bit>
#include <cstring>
#include <vector>

namespace splendor::detail {

// A maximum-colour payment spends the least possible gold. Every other payment
// substitutes some of the remaining gold for those coloured tokens, and each
// substitution vector describes exactly one payment.
using Payment = std::array<std::uint8_t, kTokenColorCount>;

static_assert(kTokenColorCount == 6 && kGemColorCount == 5);
constexpr std::uint64_t kGoldUnit = std::uint64_t{1} << 40;

inline Payment unpack_payment(const std::uint64_t bytes) {
    Payment payment;
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(payment.data(), &bytes, payment.size());
    } else {
        for (std::size_t i = 0; i < payment.size(); ++i) payment[i] = static_cast<std::uint8_t>(bytes >> (8 * i));
    }
    return payment;
}

// One byte per count, white in the low byte. Each edge replaces one coloured
// token with gold; restrict further replacements to this or a later colour so
// every node is a distinct legal payment. Children before parent gives the
// ascending coloured-payment order needed by callers.
template <typename Emit>
void visit_substitutions(std::uint64_t payment, std::uint64_t colors, int spare, const Emit& emit) {
    while (colors) {
        const auto flag = colors & -colors;  // high bit of the earliest remaining colour
        const auto unit = flag >> 7;
        const auto next = payment - unit + kGoldUnit;
        const auto later = colors & (colors - 1);
        if (spare > 1) visit_substitutions(next, (next & (255 * unit)) ? colors : later, spare - 1, emit);
        emit(next);
        colors = later;
    }
}

// Minimum gold first establishes affordability. Its five coloured counts and
// gold sum use separate lanes; even the sum for an unaffordable custom card fits.
class PaymentBudget {
public:
    explicit PaymentBudget(const PlayerState& player)
        : bonuses_(gem_lanes::load(player.bonuses.data())),
          available_(gem_lanes::add(bonuses_, gem_lanes::load(player.tokens.data()))),
          gold_(player.tokens[kGemColorCount]) {}

    std::uint64_t colored_cost(const Card& card) const {
        return gem_lanes::bytes(gem_lanes::shortfall(gem_lanes::load(card.cost.data()), bonuses_));
    }

    std::uint64_t minimum(const Card& card) const {
        const auto cost = gem_lanes::load(card.cost.data());
        const auto deficits = gem_lanes::shortfall(cost, available_);
        const auto need = gem_lanes::shortfall(cost, bonuses_);
        const auto colored = gem_lanes::shortfall(need, deficits);
        return gem_lanes::bytes(colored) | (static_cast<std::uint64_t>(gem_lanes::sum(deficits)) * kGoldUnit);
    }

    bool affordable(std::uint64_t minimum) const { return minimum / kGoldUnit <= gold_; }

    template <typename Emit>
    void alternatives(std::uint64_t minimum, const Emit& emit) const {
        const int spare = gold_ - static_cast<int>(minimum / kGoldUnit);
        if (spare <= 0) return;
        // Counts are at most seven, so there is no carry across byte lanes.
        const auto colors = (minimum + 0x7f7f7f7f7fULL) & 0x8080808080ULL;
        visit_substitutions(minimum, colors, spare, emit);
    }

    std::uint64_t missing_bonuses(const Noble& noble) const {
        return gem_lanes::bytes(gem_lanes::shortfall(gem_lanes::load(noble.requirements.data()), bonuses_));
    }

    // The bonuses and the bonuses plus tokens, one byte per colour, white lowest.
    std::uint64_t bonus_bytes() const { return gem_lanes::bytes(bonuses_); }
    std::uint64_t available_bytes() const { return gem_lanes::bytes(available_); }
    unsigned gold() const { return gold_; }

private:
    gem_lanes::Counts bonuses_, available_;
    unsigned gold_;
};

inline void payment_variants(const PlayerState& player, const Card& card, std::vector<Payment>& out) {
    out.clear();
    const PaymentBudget budget(player);
    const auto minimum = budget.minimum(card);
    if (!budget.affordable(minimum)) return;
    const auto emit = [&](std::uint64_t bytes) { out.push_back(unpack_payment(bytes)); };
    budget.alternatives(minimum, emit);
    emit(minimum);
}

}  // namespace splendor::detail
