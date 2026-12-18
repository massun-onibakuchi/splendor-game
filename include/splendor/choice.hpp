#pragma once

#include "splendor/primary.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace splendor {

// Choice identity and persisted keys depend on the committed effect, not
// the board, the catalog, or any future draw.
enum class DecisionPhase : std::uint8_t { Main, Cleanup };
std::string_view decision_phase_name(DecisionPhase phase);

// A legal choice of a decision, packed losslessly into one 64-bit word.
//
// Layout:
//   bit  0       phase (0 = Main, 1 = Cleanup)
//   bits 1..3    PrimaryFamily (0..5 for Main; 0 for Cleanup)
//   bits 4..7    Cleanup: noble_slot (0..14, or 15 = none)
//                Main: bit 4 = reservation gold (0/1), bits 5..6 = source_tier (1..3)
//   bits 8..15   eligible_nobles (SlotMask; 0 for Cleanup)
//   bits 16..63  payload (48 bits):
//                - Take:     6 x int8_t token_delta[0..5]
//                - Cleanup:  6 x uint8_t returned[0..5]
//                - Buy*:     bits 16..39 = 6 x 4-bit payment[0..5],
//                            bits 40..51 = target_card_id,
//                            bits 52..55 = slot (market or reserve),
//                            bits 56..59 = reserve_owner (BuyReserved)
//                - ReserveVisible: bits 40..51 = target_card_id, bits 52..55 = source_slot
//                - ReserveBlind / PassForced: 0
class TurnChoice {
public:
    static constexpr std::uint64_t kPhaseMask = 1ULL;
    static constexpr unsigned kFamilyShift = 1;
    static constexpr unsigned kGoldShift = 4;
    static constexpr unsigned kTierShift = 5;
    static constexpr unsigned kNobleSlotShift = 4;
    static constexpr unsigned kEligibleShift = 8;
    static constexpr unsigned kPayloadShift = 16;
    static constexpr unsigned kCardShift = 40;
    static constexpr unsigned kSlotShift = 52;
    static constexpr unsigned kOwnerShift = 56;
    static constexpr std::uint8_t kNoNobleSlot = 0xFU;

    constexpr TurnChoice() noexcept = default;
    constexpr explicit TurnChoice(const std::uint64_t raw) noexcept : bits_(raw) {}

    constexpr std::uint64_t raw() const noexcept { return bits_; }
    constexpr DecisionPhase phase() const noexcept {
        return (bits_ & kPhaseMask) ? DecisionPhase::Cleanup : DecisionPhase::Main;
    }
    constexpr bool is_main() const noexcept { return (bits_ & kPhaseMask) == 0; }
    constexpr bool is_cleanup() const noexcept { return (bits_ & kPhaseMask) != 0; }
    constexpr PrimaryFamily family() const noexcept {
        return static_cast<PrimaryFamily>((bits_ >> kFamilyShift) & 7ULL);
    }
    constexpr SlotMask eligible_nobles() const noexcept {
        return static_cast<SlotMask>((bits_ >> kEligibleShift) & 0xFFULL);
    }

    constexpr TurnChoice with_eligible_nobles(const SlotMask eligible) const noexcept {
        return TurnChoice((bits_ & ~(0xFFULL << kEligibleShift))
                          | (static_cast<std::uint64_t>(eligible) << kEligibleShift));
    }
    constexpr void set_eligible_nobles(const SlotMask eligible) noexcept {
        bits_ = (bits_ & ~(0xFFULL << kEligibleShift))
            | (static_cast<std::uint64_t>(eligible) << kEligibleShift);
    }
    constexpr void set_target_card_id(const std::uint16_t card_id) noexcept {
        bits_ = (bits_ & ~(0xFFFULL << kCardShift))
            | (static_cast<std::uint64_t>(card_id & 0xFFFU) << kCardShift);
    }

    constexpr bool is_null_take() const noexcept {
        return (bits_ & ~(0xFFULL << kEligibleShift)) == 0;
    }

    constexpr std::int8_t token_delta(const std::size_t color) const noexcept {
        if (!is_main()) return 0;
        const PrimaryFamily f = family();
        if (f == PrimaryFamily::Take) {
            return static_cast<std::int8_t>((bits_ >> (kPayloadShift + 8 * color)) & 0xFFULL);
        }
        if ((f == PrimaryFamily::ReserveVisible || f == PrimaryFamily::ReserveBlind)
            && color == static_cast<std::size_t>(Color::Gold)) {
            return static_cast<std::int8_t>((bits_ >> kGoldShift) & 1ULL);
        }
        return 0;
    }

    constexpr std::array<std::int8_t, kTokenColorCount> token_delta() const noexcept {
        std::array<std::int8_t, kTokenColorCount> delta{};
        if (!is_main()) return delta;
        const PrimaryFamily f = family();
        if (f == PrimaryFamily::Take) {
            for (std::size_t c = 0; c < kTokenColorCount; ++c) {
                delta[c] = static_cast<std::int8_t>((bits_ >> (kPayloadShift + 8 * c)) & 0xFFULL);
            }
        } else if (f == PrimaryFamily::ReserveVisible || f == PrimaryFamily::ReserveBlind) {
            delta[static_cast<std::size_t>(Color::Gold)] =
                static_cast<std::int8_t>((bits_ >> kGoldShift) & 1ULL);
        }
        return delta;
    }

    constexpr std::uint8_t payment(const std::size_t color) const noexcept {
        if (!is_main()) return 0;
        const PrimaryFamily f = family();
        if (f != PrimaryFamily::BuyVisible && f != PrimaryFamily::BuyReserved) return 0;
        return static_cast<std::uint8_t>((bits_ >> (kPayloadShift + 4 * color)) & 0xFULL);
    }

    constexpr std::array<std::uint8_t, kTokenColorCount> payment() const noexcept {
        std::array<std::uint8_t, kTokenColorCount> pay{};
        if (!is_main()) return pay;
        const PrimaryFamily f = family();
        if (f == PrimaryFamily::BuyVisible || f == PrimaryFamily::BuyReserved) {
            for (std::size_t c = 0; c < kTokenColorCount; ++c) {
                pay[c] = static_cast<std::uint8_t>((bits_ >> (kPayloadShift + 4 * c)) & 0xFULL);
            }
        }
        return pay;
    }

    constexpr std::uint8_t returned(const std::size_t color) const noexcept {
        if (!is_cleanup()) return 0;
        return static_cast<std::uint8_t>((bits_ >> (kPayloadShift + 8 * color)) & 0xFFULL);
    }

    constexpr std::array<std::uint8_t, kTokenColorCount> returned() const noexcept {
        std::array<std::uint8_t, kTokenColorCount> out{};
        if (is_cleanup()) {
            for (std::size_t c = 0; c < kTokenColorCount; ++c) {
                out[c] = static_cast<std::uint8_t>((bits_ >> (kPayloadShift + 8 * c)) & 0xFFULL);
            }
        }
        return out;
    }

    constexpr std::optional<std::uint8_t> source_tier() const noexcept {
        if (!is_main()) return std::nullopt;
        const PrimaryFamily f = family();
        if (f == PrimaryFamily::Take || f == PrimaryFamily::PassForced) return std::nullopt;
        return static_cast<std::uint8_t>((bits_ >> kTierShift) & 3ULL);
    }

    constexpr std::optional<std::uint8_t> source_slot() const noexcept {
        if (!is_main()) return std::nullopt;
        const PrimaryFamily f = family();
        if (f != PrimaryFamily::ReserveVisible && f != PrimaryFamily::BuyVisible) return std::nullopt;
        return static_cast<std::uint8_t>((bits_ >> kSlotShift) & 0xFULL);
    }

    constexpr std::optional<std::uint8_t> reserve_owner() const noexcept {
        if (!is_main() || family() != PrimaryFamily::BuyReserved) return std::nullopt;
        return static_cast<std::uint8_t>((bits_ >> kOwnerShift) & 0xFULL);
    }

    constexpr std::optional<std::uint8_t> reserve_slot() const noexcept {
        if (!is_main() || family() != PrimaryFamily::BuyReserved) return std::nullopt;
        return static_cast<std::uint8_t>((bits_ >> kSlotShift) & 0xFULL);
    }

    constexpr std::optional<std::uint16_t> target_card_id() const noexcept {
        if (!is_main()) return std::nullopt;
        const PrimaryFamily f = family();
        if (f != PrimaryFamily::ReserveVisible && f != PrimaryFamily::BuyVisible
            && f != PrimaryFamily::BuyReserved) {
            return std::nullopt;
        }
        return static_cast<std::uint16_t>((bits_ >> kCardShift) & 0xFFFULL);
    }

    constexpr std::optional<std::uint8_t> noble_slot() const noexcept {
        if (!is_cleanup()) return std::nullopt;
        const auto slot = static_cast<std::uint8_t>((bits_ >> kNobleSlotShift) & 0xFULL);
        if (slot == kNoNobleSlot) return std::nullopt;
        return slot;
    }

    constexpr Primary primary() const noexcept {
        Primary p{};
        if (!is_main()) return p;
        p.family = family();
        p.token_delta = token_delta();
        p.payment = payment();
        p.source_tier = source_tier();
        p.source_slot = source_slot();
        p.reserve_owner = reserve_owner();
        p.reserve_slot = reserve_slot();
        p.target_card_id = target_card_id();
        return p;
    }

    static constexpr TurnChoice take(
        const std::array<std::int8_t, kTokenColorCount>& delta,
        const SlotMask eligible = 0) noexcept {
        std::uint64_t bits = static_cast<std::uint64_t>(eligible) << kEligibleShift;
        for (std::size_t c = 0; c < kTokenColorCount; ++c) {
            bits |= static_cast<std::uint64_t>(static_cast<std::uint8_t>(delta[c]))
                << (kPayloadShift + 8 * c);
        }
        return TurnChoice(bits);
    }

    static constexpr TurnChoice reserve_visible(
        const std::uint8_t tier,
        const std::uint8_t slot,
        const std::uint16_t card_id,
        const bool gold,
        const SlotMask eligible = 0) noexcept {
        return TurnChoice(
            (static_cast<std::uint64_t>(PrimaryFamily::ReserveVisible) << kFamilyShift)
            | (static_cast<std::uint64_t>(gold ? 1 : 0) << kGoldShift)
            | (static_cast<std::uint64_t>(tier & 3U) << kTierShift)
            | (static_cast<std::uint64_t>(eligible) << kEligibleShift)
            | (static_cast<std::uint64_t>(card_id & 0xFFFU) << kCardShift)
            | (static_cast<std::uint64_t>(slot & 0xFU) << kSlotShift));
    }

    static constexpr TurnChoice reserve_blind(
        const std::uint8_t tier,
        const bool gold,
        const SlotMask eligible = 0) noexcept {
        return TurnChoice(
            (static_cast<std::uint64_t>(PrimaryFamily::ReserveBlind) << kFamilyShift)
            | (static_cast<std::uint64_t>(gold ? 1 : 0) << kGoldShift)
            | (static_cast<std::uint64_t>(tier & 3U) << kTierShift)
            | (static_cast<std::uint64_t>(eligible) << kEligibleShift));
    }

    static constexpr TurnChoice buy_visible(
        const std::uint8_t tier,
        const std::uint8_t slot,
        const std::uint16_t card_id,
        const std::array<std::uint8_t, kTokenColorCount>& pay,
        const SlotMask eligible = 0) noexcept {
        std::uint64_t bits =
            (static_cast<std::uint64_t>(PrimaryFamily::BuyVisible) << kFamilyShift)
            | (static_cast<std::uint64_t>(tier & 3U) << kTierShift)
            | (static_cast<std::uint64_t>(eligible) << kEligibleShift)
            | (static_cast<std::uint64_t>(card_id & 0xFFFU) << kCardShift)
            | (static_cast<std::uint64_t>(slot & 0xFU) << kSlotShift);
        for (std::size_t c = 0; c < kTokenColorCount; ++c) {
            bits |= static_cast<std::uint64_t>(pay[c] & 0xFU) << (kPayloadShift + 4 * c);
        }
        return TurnChoice(bits);
    }

    static constexpr TurnChoice buy_reserved(
        const std::uint8_t tier,
        const std::uint8_t owner,
        const std::uint8_t slot,
        const std::uint16_t card_id,
        const std::array<std::uint8_t, kTokenColorCount>& pay,
        const SlotMask eligible = 0) noexcept {
        std::uint64_t bits =
            (static_cast<std::uint64_t>(PrimaryFamily::BuyReserved) << kFamilyShift)
            | (static_cast<std::uint64_t>(tier & 3U) << kTierShift)
            | (static_cast<std::uint64_t>(eligible) << kEligibleShift)
            | (static_cast<std::uint64_t>(card_id & 0xFFFU) << kCardShift)
            | (static_cast<std::uint64_t>(slot & 0xFU) << kSlotShift)
            | (static_cast<std::uint64_t>(owner & 0xFU) << kOwnerShift);
        for (std::size_t c = 0; c < kTokenColorCount; ++c) {
            bits |= static_cast<std::uint64_t>(pay[c] & 0xFU) << (kPayloadShift + 4 * c);
        }
        return TurnChoice(bits);
    }

    static constexpr TurnChoice pass_forced(const SlotMask eligible = 0) noexcept {
        return TurnChoice(
            (static_cast<std::uint64_t>(PrimaryFamily::PassForced) << kFamilyShift)
            | (static_cast<std::uint64_t>(eligible) << kEligibleShift));
    }

    static constexpr TurnChoice cleanup(
        const std::array<std::uint8_t, kTokenColorCount>& ret,
        const std::optional<std::uint8_t> noble = std::nullopt) noexcept {
        const std::uint8_t slot = noble ? (*noble & 0xFU) : kNoNobleSlot;
        std::uint64_t bits = kPhaseMask | (static_cast<std::uint64_t>(slot) << kNobleSlotShift);
        for (std::size_t c = 0; c < kTokenColorCount; ++c) {
            bits |= static_cast<std::uint64_t>(ret[c]) << (kPayloadShift + 8 * c);
        }
        return TurnChoice(bits);
    }

    static constexpr TurnChoice from_primary(
        const Primary& primary,
        const SlotMask eligible = 0) noexcept {
        switch (primary.family) {
            case PrimaryFamily::Take:
                return take(primary.token_delta, eligible);
            case PrimaryFamily::ReserveVisible:
                return reserve_visible(
                    primary.source_tier.value_or(0), primary.source_slot.value_or(0),
                    primary.target_card_id.value_or(0),
                    primary.token_delta[static_cast<std::size_t>(Color::Gold)] != 0, eligible);
            case PrimaryFamily::ReserveBlind:
                return reserve_blind(
                    primary.source_tier.value_or(0),
                    primary.token_delta[static_cast<std::size_t>(Color::Gold)] != 0, eligible);
            case PrimaryFamily::BuyVisible:
                return buy_visible(
                    primary.source_tier.value_or(0), primary.source_slot.value_or(0),
                    primary.target_card_id.value_or(0), primary.payment, eligible);
            case PrimaryFamily::BuyReserved:
                return buy_reserved(
                    primary.source_tier.value_or(0), primary.reserve_owner.value_or(0),
                    primary.reserve_slot.value_or(0), primary.target_card_id.value_or(0),
                    primary.payment, eligible);
            case PrimaryFamily::PassForced:
                return pass_forced(eligible);
        }
        return TurnChoice{};
    }

    constexpr bool operator==(const TurnChoice&) const noexcept = default;

private:
    std::uint64_t bits_{};
};
static_assert(sizeof(TurnChoice) == 8);

// A MAIN choice that reserves a tier's top card unseen.
inline constexpr bool is_blind_reservation(const TurnChoice& choice) noexcept {
    return choice.is_main() && choice.family() == PrimaryFamily::ReserveBlind;
}

// `main|<primary effect key>` or `cleanup|d=<six returned counts>|n=<slot or ->`.
std::string choice_key(const TurnChoice& choice);

// The choice of `choices` whose `choice_key` is `action_key`; rejects any other key.
const TurnChoice& find_choice(
    const std::vector<TurnChoice>& choices,
    std::string_view action_key);

namespace detail {
// Appends a MAIN choice's primary key, `<family>|d=..|p=..|z=<zone>[|t=][|s=][|o=][|r=][|c=]`,
// to `output`.
void append_primary_key(std::string& output, const Primary& primary);

// Appends `choice_key(choice)` to `output`, so a writer of many keys reuses one buffer.
void append_choice_key(std::string& output, const TurnChoice& choice);

}  // namespace detail

}  // namespace splendor
