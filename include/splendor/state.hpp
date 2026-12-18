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

// Sentinel-packed optional small identifier (`Storage` bytes). Out-of-range values
// saturate to `kInvalid`, so downstream validation still rejects unknown IDs.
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

// One reserved development card. `card_id` is absent exactly when the state's knowledge
// does not carry the identity: a blind reservation made by a seat other than the one
// whose knowledge the state holds. A concealed reserve was drawn blind and is still
// known to its owner alone; it becomes public only by being purchased.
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

// A game state together with the knowledge it carries. Knowledge lives only in the
// reserve identities: the unknown set holds every card whose location this state
// cannot name -- the physical deck plus the concealed reserves without an identity. A
// state carrying every identity is omniscient (the environment's ground truth or a
// hypothetical world a search samples); `observe` projects it to one seat's knowledge.
//
// `player_count` seats play, in cyclic order from `starting_player`; the remaining
// entries of `players` are empty, as are the visible-noble slots past
// `visible_noble_count(player_count)`.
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

// The seated players, in seat order.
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

// `Stable` is a turn-start state. `Intermediate` is a within-turn state of the staged
// surface: at most thirteen tokens held by the acting seat (every other seat ended its
// turn within ten), one draw still owed (a vacant market slot or a reserve awaiting its
// blind draw), and the endgame trigger not yet recorded. Every
// other invariant -- card, noble and token conservation, tier placement, reserve
// bounds, knowledge consistency -- holds in both.
enum class StateBoundary : std::uint8_t { Stable, Intermediate };

ValidationResult validate_state(
    const State& state,
    std::uint32_t max_game_plies,
    const Catalog& catalog,
    bool require_nonterminal = true,
    StateBoundary boundary = StateBoundary::Stable);

// The setup of a `player_count`-seat game: shuffled decks and nobles, the seat count's
// supply, seat 0 to start. Two seats' setup draws the same cards and nobles from a seed
// as any other count's, which only reveals more nobles.
State initial_state(
    const Catalog& catalog,
    std::uint8_t player_count,
    std::uint32_t max_game_plies,
    std::uint64_t setup_seed);

std::size_t token_count(const PlayerState& player) noexcept;
std::size_t reserve_count(const PlayerState& player) noexcept;

// The seat acting after `seat` in turn order.
constexpr std::uint8_t next_seat(const State& state, const std::uint8_t seat) noexcept {
    return static_cast<std::uint8_t>((seat + 1) % state.player_count);
}

// Whether the acting seat closes the round: the last seat before the starting player.
// Only its turn can end the game before the ply cap.
constexpr bool closes_round(const State& state) noexcept {
    return next_seat(state, state.current_player) == state.starting_player;
}

// Per tier, the cards the state cannot place (`unknown`) and, of those, the cards
// physically in the deck (`deck`): the tier's unknown cards that are not concealed
// reserves without an identity. Refill and blind-reserve legality read `deck`, never
// the unknown set. Three set intersections and one pass over the reserves.
struct TierCounts {
    std::array<std::size_t, kTierCount> unknown{};
    std::array<std::size_t, kTierCount> deck{};
};
TierCounts tier_counts(const State& state, const Catalog& catalog);

namespace detail {
// No market gap with a nonempty deck, and no unresolved blind draw for the actor.
ValidationResult validate_resolved_draws(const State& state, const Catalog& catalog);
}  // namespace detail

// Whether every reserve of `seat` carries its identity.
bool knows_own_reserves(const State& state, std::uint8_t seat) noexcept;

// Whether every reserve of every seat carries its identity.
bool omniscient(const State& state) noexcept;

// Whether `state` is exactly as `observer` knows it -- `observe(state, observer) == state`
// -- without building the projection: the observer knows its own reserves and no other
// seat's concealed reserve carries an identity.
bool observed_by(const State& state, std::uint8_t observer) noexcept;

// `state` as `observer` knows it: every concealed reserve of another seat loses its
// identity to the unknown set. Idempotent. Throws when `state` lacks the observer's own
// reserve identities, since knowledge cannot be manufactured from a narrower view.
State observe(const State& state, std::uint8_t observer);

}  // namespace splendor
