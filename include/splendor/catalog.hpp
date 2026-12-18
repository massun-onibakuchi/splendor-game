#pragma once

#include "splendor/card_set.hpp"

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace splendor {

namespace detail {
class PurchaseSet;
}  // namespace detail

struct Card {
    std::uint16_t id{};
    std::uint8_t tier{};
    Color bonus{};
    std::uint8_t prestige{};
    std::array<std::uint8_t, kGemColorCount> cost{};
    bool operator==(const Card&) const = default;
};

struct Noble {
    std::uint16_t id{};
    std::uint8_t prestige{};
    std::array<std::uint8_t, kGemColorCount> requirements{};
    bool operator==(const Noble&) const = default;
};

// Identity: declared contract and SHA-256 of the RFC 8785 payload.
class Catalog {
public:
    // Validates standard shape and dense IDs, from a file or JSON text.
    static Catalog load(const std::filesystem::path& path);
    static Catalog parse(std::string_view text);

    const Card& card(const std::uint16_t id) const {
        if (id >= cards_.size()) [[unlikely]] throw_unknown_card();
        return cards_[id];
    }
    const Noble& noble(const std::uint16_t id) const {
        if (id >= nobles_.size()) [[unlikely]] throw_unknown_noble();
        return nobles_[id];
    }
    const std::array<Card, kCardCount>& cards() const noexcept { return cards_; }
    const std::array<Noble, kNobleCount>& nobles() const noexcept { return nobles_; }
    const CardSet& card_ids_for_tier(std::uint8_t tier) const {
        if (tier < 1 || tier > kTierCount) [[unlikely]] throw_unknown_tier();
        return tiers_[tier - 1];
    }
    unsigned minimum_noble_bonuses() const noexcept { return minimum_noble_bonuses_; }
    const std::string& contract() const noexcept { return contract_; }
    const std::string& payload_sha256() const noexcept { return payload_sha256_; }

private:
    friend class detail::PurchaseSet;

    [[noreturn]] static void throw_unknown_card();
    [[noreturn]] static void throw_unknown_noble();
    [[noreturn]] static void throw_unknown_tier();

    std::array<CardSet, kTierCount> tiers_{};
    std::array<Card, kCardCount> cards_{};
    std::array<Noble, kNobleCount> nobles_{};
    // One packed cost/identity word per card (src/purchase_set.hpp).
    std::array<std::uint64_t, kCardCount> purchase_words_{};
    // Five sets for gold-free affordability.
    static constexpr unsigned kMaxBudget = kCardCount + gem_supply(kMaxPlayers);
    std::array<std::array<CardSet, kMaxBudget + 1>, kGemColorCount> within_budget_{};
    unsigned minimum_noble_bonuses_{};
    std::string contract_;
    std::string payload_sha256_;
};

}  // namespace splendor
