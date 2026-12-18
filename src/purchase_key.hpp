#pragma once

#include "splendor/catalog.hpp"

// Purchase ordering: visible flag, six payment bytes (white first), tier-major
// position, bonus colour, card ID. The catalog precomputes just cost and identity;
// it need not know about a player's budget, a decision, or the SIMD quoter.
namespace splendor::detail::purchase_key {

inline constexpr std::uint64_t kVisibleBuy = std::uint64_t{1} << 63;
inline constexpr unsigned kPositionShift = 10;
inline constexpr unsigned kBonusShift = 7;
static_assert(kCardCount <= (1U << kBonusShift) && kGemColorCount <= 8 && kMarketSlotCount <= 16);

constexpr std::uint64_t catalog_word(const Card& card) noexcept {
    std::uint64_t word = (static_cast<std::uint64_t>(card.bonus) << kBonusShift) | card.id;
    for (std::size_t color = 0; color < card.cost.size(); ++color) {
        word |= static_cast<std::uint64_t>(card.cost[color]) << (56 - 8 * color);
    }
    return word;
}

constexpr unsigned position(const std::uint64_t key) noexcept { return (key >> kPositionShift) & 15U; }
constexpr unsigned bonus(const std::uint64_t key) noexcept { return (key >> kBonusShift) & 7U; }
constexpr unsigned card_id(const std::uint64_t key) noexcept { return key & ((1U << kBonusShift) - 1); }

}  // namespace splendor::detail::purchase_key
