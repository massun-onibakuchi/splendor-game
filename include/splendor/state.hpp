#pragma once

#include "splendor/contracts.hpp"
#include "splendor/catalog.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace splendor {

// Out-of-range IDs saturate to the invalid sentinel.
template <typename T, typename Storage, Storage kNone, Storage kInvalid>
class CompactOptionalId {
public:
    using value_type = T;
    static constexpr Storage kEmptyRaw = kNone;

    constexpr CompactOptionalId() noexcept = default;
    constexpr CompactOptionalId(std::nullopt_t) noexcept {}
    constexpr CompactOptionalId(const T value) noexcept
        : raw_(value < kInvalid ? static_cast<Storage>(value) : kInvalid) {}
    constexpr CompactOptionalId(const std::optional<T> value) noexcept
        : raw_(value ? (*value < kInvalid ? static_cast<Storage>(*value) : kInvalid) : kNone) {}

    constexpr CompactOptionalId& operator=(std::nullopt_t) noexcept {
        raw_ = kNone;
        return *this;
    }
    constexpr CompactOptionalId& operator=(const T value) noexcept {
        raw_ = value < kInvalid ? static_cast<Storage>(value) : kInvalid;
        return *this;
    }
    constexpr CompactOptionalId& operator=(const std::optional<T> value) noexcept {
        raw_ = value ? (*value < kInvalid ? static_cast<Storage>(*value) : kInvalid) : kNone;
        return *this;
    }

    constexpr bool has_value() const noexcept { return raw_ != kNone; }
    constexpr explicit operator bool() const noexcept { return has_value(); }
    constexpr T operator*() const noexcept { return static_cast<T>(raw_); }
    constexpr T value() const {
        if (!has_value()) throw std::bad_optional_access();
        return static_cast<T>(raw_);
    }
    constexpr T value_or(const T fallback) const noexcept {
        return has_value() ? static_cast<T>(raw_) : fallback;
    }
    constexpr Storage raw() const noexcept { return raw_; }
    constexpr void reset() noexcept { raw_ = kNone; }
    constexpr operator std::optional<T>() const noexcept {
        return has_value() ? std::optional<T>(static_cast<T>(raw_)) : std::nullopt;
    }

    constexpr bool operator==(const CompactOptionalId&) const noexcept = default;
    constexpr bool operator==(std::nullopt_t) const noexcept { return !has_value(); }
    constexpr bool operator==(const T value) const noexcept {
        return has_value() && static_cast<T>(raw_) == value;
    }
    constexpr bool operator==(const std::optional<T> other) const noexcept {
        return has_value() == other.has_value()
            && (!has_value() || static_cast<T>(raw_) == *other);
    }

private:
    Storage raw_{kNone};
};

static_assert(kCardCount < 0xFE && kNobleCount < 0xFE && kMaxPlayers < 0xFE);
using OptionalCardId = CompactOptionalId<std::uint16_t, std::uint8_t, 0xFF, 0xFE>;
using OptionalSeatId = CompactOptionalId<std::uint8_t, std::uint8_t, 0xFF, 0xFE>;
static_assert(sizeof(OptionalCardId) == 1 && sizeof(OptionalSeatId) == 1);

// Null identity means unknown; concealed cards are private until purchase.
struct Reserve {
    std::uint8_t tier{};
    bool concealed{};
    OptionalCardId card_id;
    constexpr Reserve() = default;
    constexpr Reserve(const std::uint8_t tier, const OptionalCardId card, const bool hidden)
        : tier(tier), concealed(hidden), card_id(card) {}
    constexpr bool operator==(const Reserve&) const = default;
};

// Packed optional reserve slot (4 bytes vs 8 bytes for `std::optional<Reserve>`).
class ReserveSlot {
public:
    using value_type = Reserve;

    constexpr ReserveSlot() noexcept = default;
    constexpr ReserveSlot(std::nullopt_t) noexcept {}
    constexpr ReserveSlot(const Reserve& value) noexcept : value_(value), occupied_(true) {}
    constexpr ReserveSlot(const std::optional<Reserve>& value) noexcept
        : value_(value ? *value : Reserve{}), occupied_(value.has_value()) {}

    constexpr ReserveSlot& operator=(std::nullopt_t) noexcept {
        reset();
        return *this;
    }
    constexpr ReserveSlot& operator=(const Reserve& value) noexcept {
        value_ = value;
        occupied_ = true;
        return *this;
    }
    constexpr ReserveSlot& operator=(const std::optional<Reserve>& value) noexcept {
        if (value) {
            value_ = *value;
            occupied_ = true;
        } else {
            reset();
        }
        return *this;
    }

    constexpr bool has_value() const noexcept { return occupied_; }
    constexpr explicit operator bool() const noexcept { return occupied_; }
    constexpr Reserve& operator*() noexcept { return value_; }
    constexpr const Reserve& operator*() const noexcept { return value_; }
    constexpr Reserve* operator->() noexcept { return &value_; }
    constexpr const Reserve* operator->() const noexcept { return &value_; }
    constexpr Reserve& value() {
        if (!occupied_) throw std::bad_optional_access();
        return value_;
    }
    constexpr const Reserve& value() const {
        if (!occupied_) throw std::bad_optional_access();
        return value_;
    }
    constexpr void reset() noexcept {
        value_ = {};
        occupied_ = false;
    }
    constexpr operator std::optional<Reserve>() const noexcept {
        return occupied_ ? std::optional<Reserve>(value_) : std::nullopt;
    }

    constexpr bool operator==(const ReserveSlot&) const noexcept = default;
    constexpr bool operator==(std::nullopt_t) const noexcept { return !occupied_; }

private:
    Reserve value_{};
    bool occupied_{};
};
static_assert(sizeof(ReserveSlot) == 4);

struct PlayerState {
    std::array<std::uint8_t, kTokenColorCount> tokens{};
    std::array<std::uint8_t, kGemColorCount> bonuses{};
    std::uint16_t prestige{};
    std::uint8_t purchased_cards{};
    std::uint8_t noble_count{};
    std::array<ReserveSlot, kReserveSlotsPerPlayer> reserves{};
    bool operator==(const PlayerState&) const = default;
};
static_assert(sizeof(PlayerState) == 28);

// Unknowns = deck plus unidentified reserves. Unseated players and excess noble slots are empty.
struct State {
    CardSet unknown_card_ids;
    std::uint32_t game_ply{};
    std::array<PlayerState, kMaxPlayers> players{};
    std::array<OptionalCardId, kMarketSlotCount> market_card_ids{};
    std::array<OptionalCardId, kMaxVisibleNobles> noble_ids{};
    std::array<std::uint8_t, kTokenColorCount> bank_tokens{};
    std::uint8_t player_count{};
    std::uint8_t current_player{};
    std::uint8_t starting_player{};
    bool endgame_triggered{};
    OptionalSeatId endgame_trigger_player;
    bool operator==(const State&) const = default;
};
static_assert(sizeof(State) == 160);

inline std::span<const PlayerState> seated(const State& state) noexcept {
    return {state.players.data(), state.player_count};
}
inline std::span<PlayerState> seated(State& state) noexcept {
    return {state.players.data(), state.player_count};
}

struct ValidationResult {
    bool valid{};
    std::string message;
    explicit operator bool() const noexcept { return valid; }
};

// Intermediate allows actor overflow to 13, one owed draw and an unrecorded target.
enum class StateBoundary : std::uint8_t { Stable, Intermediate };

ValidationResult validate_state(
    const State& state,
    std::uint32_t max_game_plies,
    const Catalog& catalog,
    bool require_nonterminal = true,
    StateBoundary boundary = StateBoundary::Stable);

// Seat 0 starts; the seed fixes deck and noble order across seat counts.
State initial_state(
    const Catalog& catalog,
    std::uint8_t player_count,
    std::uint32_t max_game_plies,
    std::uint64_t setup_seed);

std::size_t token_count(const PlayerState& player) noexcept;
std::size_t reserve_count(const PlayerState& player) noexcept;

constexpr std::uint8_t next_seat(const State& state, const std::uint8_t seat) noexcept {
    return static_cast<std::uint8_t>((seat + 1) % state.player_count);
}

// The seat before the starter closes the round.
constexpr bool closes_round(const State& state) noexcept {
    return next_seat(state, state.current_player) == state.starting_player;
}

// Physical deck = tier unknowns minus unidentified reserves. Use deck size for draw legality.
struct TierCounts {
    std::array<std::size_t, kTierCount> unknown{};
    std::array<std::size_t, kTierCount> deck{};
};
TierCounts tier_counts(const State& state, const Catalog& catalog);

bool knows_own_reserves(const State& state, std::uint8_t seat) noexcept;

bool omniscient(const State& state) noexcept;

// Equivalent to observe(state, observer) == state without projecting.
bool observed_by(const State& state, std::uint8_t observer) noexcept;

// Move others' concealed IDs to unknowns. Reject missing own identities.
State observe(const State& state, std::uint8_t observer);

// Equivalent to observe_public(state) == state: no concealed reserve carries its ID.
bool observed_publicly(const State& state) noexcept;

// Move every concealed ID, owners' included, to unknowns: what spectators know.
State observe_public(const State& state);

}  // namespace splendor
