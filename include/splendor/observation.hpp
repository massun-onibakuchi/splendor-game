#pragma once

#include "splendor/json.hpp"
#include "splendor/turn.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

// One position, the pending decision or a finished game's final position, as a seat or the public
// knows it: the form game knowledge takes across a process boundary
// (docs/specs/observations.md#observation-encoding).
namespace splendor {

inline constexpr std::string_view kObservationContract = "splendor-observation-v1";

struct Observation {
    Decision decision;
    // A seat, or none for the public, which knows no concealed identity.
    std::optional<std::uint8_t> observer;
    std::uint32_t max_game_plies{};
    bool operator==(const Observation&) const = default;
};

// Projects knowledge that carries the observer's, such as the world.
Observation seat_observation(const Decision& decision, std::uint8_t observer, std::uint32_t max_game_plies);
Observation public_observation(const Decision& decision, std::uint32_t max_game_plies);

// A valid pending decision or final position whose knowledge is exactly its observer's.
ValidationResult validate_observation(const Observation& observation, const Catalog& catalog);

// Fixed-width bytes, little-endian and field-major: one encoding per observation. Absent IDs,
// empty reserve cards and the public observer are kObservationAbsent; empty reserves have tier
// 0; unseated seats are empty; unlisted bytes are zero. Bit `id % 8` of unknown_card_bits
// byte `id / 8` marks an unknown card.
inline constexpr std::size_t kObservationBytes = 148;
inline constexpr std::uint8_t kObservationVersion = 1;
inline constexpr std::uint8_t kObservationAbsent = 0xFF;

struct ObservationField {
    std::string_view name;
    std::size_t offset;
    // Bytes per element: 1, 2 or 4.
    std::size_t width;
    std::size_t rank;
    std::array<std::size_t, 2> shape;
};

inline constexpr std::array<ObservationField, 21> kObservationFields{{
    {"version", 0, 1, 0, {}},
    {"player_count", 1, 1, 0, {}},
    {"observer", 2, 1, 0, {}},
    {"phase", 3, 1, 0, {}},
    {"max_game_plies", 4, 4, 0, {}},
    {"game_ply", 8, 4, 0, {}},
    {"current_player", 12, 1, 0, {}},
    {"starting_player", 13, 1, 0, {}},
    {"endgame_trigger_player", 14, 1, 0, {}},
    {"bank_tokens", 16, 1, 1, {kTokenColorCount}},
    {"noble_ids", 22, 1, 1, {kMaxVisibleNobles}},
    {"market_card_ids", 28, 1, 1, {kMarketSlotCount}},
    {"unknown_card_bits", 40, 1, 1, {12}},
    {"tokens", 52, 1, 2, {kMaxPlayers, kTokenColorCount}},
    {"bonuses", 76, 1, 2, {kMaxPlayers, kGemColorCount}},
    {"prestige", 96, 2, 1, {kMaxPlayers}},
    {"purchased_cards", 104, 1, 1, {kMaxPlayers}},
    {"noble_count", 108, 1, 1, {kMaxPlayers}},
    {"reserve_tier", 112, 1, 2, {kMaxPlayers, kReserveSlotsPerPlayer}},
    {"reserve_concealed", 124, 1, 2, {kMaxPlayers, kReserveSlotsPerPlayer}},
    {"reserve_card_id", 136, 1, 2, {kMaxPlayers, kReserveSlotsPerPlayer}},
}};

// Requires a valid observation.
void encode_observation(const Observation& observation, std::span<std::uint8_t, kObservationBytes> out) noexcept;
// Accepts exactly the canonical bytes of a valid observation.
Observation decode_observation(std::span<const std::uint8_t> bytes, const Catalog& catalog);

// The State's fields as the observer knows them, unknowns ascending, with observer, phase and cap.
Json observation_json(const Observation& observation);
Observation parse_observation(const Json& value, const Catalog& catalog);

}  // namespace splendor
