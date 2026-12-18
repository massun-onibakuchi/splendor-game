#pragma once

#include "splendor/contracts.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace splendor {

// MAIN effect; see docs/specs/staged-actions.md#primary-effects.
enum class PrimaryFamily : std::uint8_t {
    Take,
    ReserveVisible,
    ReserveBlind,
    BuyVisible,
    BuyReserved,
    PassForced,
};

// Unused fields stay empty. Tiers are 1–3; market slots are within tier.
struct Primary {
    PrimaryFamily family{};
    std::array<std::int8_t, kTokenColorCount> token_delta{};
    std::array<std::uint8_t, kTokenColorCount> payment{};
    std::optional<std::uint8_t> source_tier;
    std::optional<std::uint8_t> source_slot;
    std::optional<std::uint8_t> reserve_owner;
    std::optional<std::uint8_t> reserve_slot;
    std::optional<std::uint16_t> target_card_id;
    bool operator==(const Primary&) const = default;
};

// Zero delta: only at ten tokens with an available take.
inline bool is_null_take(const Primary& primary) noexcept {
    if (primary.family != PrimaryFamily::Take) return false;
    for (const std::int8_t delta : primary.token_delta) {
        if (delta != 0) return false;
    }
    return true;
}

// Stable family name for keys and rendering.
std::string_view primary_family_name(PrimaryFamily family);

}  // namespace splendor
