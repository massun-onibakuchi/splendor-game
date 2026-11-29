#pragma once

#include "splendor/state.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

#if defined(__SSE2__) && defined(__x86_64__)
#include <emmintrin.h>
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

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

// One actor budget for all market and reserved cards. Unsigned saturating
// differences compute five independent shortfalls without a branch per colour.
class PaymentBudget {
public:
    explicit PaymentBudget(const PlayerState& player) : gold_(player.tokens[kGemColorCount]) {
#if defined(__SSE2__) && defined(__x86_64__)
        bonuses_ = _mm_cvtsi64_si128(gem_bytes(player.bonuses.data()));
        available_ = _mm_adds_epu8(bonuses_, _mm_cvtsi64_si128(gem_bytes(player.tokens.data())));
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
        bonuses_ = vcreate_u8(gem_bytes(player.bonuses.data()));
        available_ = vqadd_u8(bonuses_, vcreate_u8(gem_bytes(player.tokens.data())));
#else
        bonuses_ = player.bonuses;
        for (std::size_t i = 0; i < kGemColorCount; ++i) available_[i] = bonuses_[i] + player.tokens[i];
#endif
    }

    template <typename Emit>
    void payments(const Card& card, const Emit& emit) const {
        Payment payment{};
#if defined(__SSE2__) && defined(__x86_64__)
        const auto cost = _mm_cvtsi64_si128(gem_bytes(card.cost.data()));
        const auto deficits = _mm_subs_epu8(cost, available_);
        const int gold = _mm_cvtsi128_si32(_mm_sad_epu8(deficits, _mm_setzero_si128()));
        if (gold > gold_) return;
        const auto colored = _mm_sub_epi8(_mm_subs_epu8(cost, bonuses_), deficits);
        const auto word = _mm_cvtsi128_si64(colored);
        std::memcpy(payment.data(), &word, kGemColorCount);
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
        const auto cost = vcreate_u8(gem_bytes(card.cost.data()));
        const auto deficits = vqsub_u8(cost, available_);
        const int gold = vaddlv_u8(deficits);
        if (gold > gold_) return;
        const auto colored = vsub_u8(vqsub_u8(cost, bonuses_), deficits);
        const auto word = vget_lane_u64(vreinterpret_u64_u8(colored), 0);
        std::memcpy(payment.data(), &word, kGemColorCount);
#else
        int gold = 0;
        for (std::size_t i = 0; i < kGemColorCount; ++i) {
            const int deficit = std::max(0, static_cast<int>(card.cost[i]) - available_[i]);
            gold += deficit;
            payment[i] = static_cast<std::uint8_t>(
                std::max(0, static_cast<int>(card.cost[i]) - bonuses_[i]) - deficit);
        }
        if (gold > gold_) return;
#endif
        payment[kGemColorCount] = static_cast<std::uint8_t>(gold);
        if (gold == gold_) emit(payment);
        else visit_substitutions(payment, 0, gold_ - gold, emit);
    }

private:
#if (defined(__SSE2__) && defined(__x86_64__)) || (defined(__AARCH64EL__) && defined(__ARM_NEON))
    // Load only the five bytes owned by the array, never padding or the next card.
    static std::uint64_t gem_bytes(const std::uint8_t* data) {
        static_assert(kGemColorCount == 5);
        std::uint32_t first;
        std::memcpy(&first, data, sizeof(first));
        return first | (static_cast<std::uint64_t>(data[4]) << 32);
    }
#endif
#if defined(__SSE2__) && defined(__x86_64__)
    __m128i bonuses_, available_;
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
    uint8x8_t bonuses_, available_;
#else
    std::array<std::uint8_t, kGemColorCount> bonuses_;
    std::array<int, kGemColorCount> available_;
#endif
    int gold_;
};

inline void payment_variants(const PlayerState& player, const Card& card, std::vector<Payment>& out) {
    out.clear();
    PaymentBudget(player).payments(card, [&](const Payment& payment) { out.push_back(payment); });
}

}  // namespace splendor::detail
