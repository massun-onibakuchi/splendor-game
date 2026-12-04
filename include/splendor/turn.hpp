#pragma once

#include "splendor/catalog.hpp"
#include "splendor/primary.hpp"
#include "splendor/terminal.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace splendor {

// Canonical staged-action turn (`splendor-staged-action-v1`, docs/specs/staged-actions.md):
//
//   MAIN -> primary effect -> draw, when owed -> joint CLEANUP -> turn end
//
// MAIN commits one family-consistent primary effect; the draw is the public refill of
// a vacated market slot or the private draw of a blind reservation, revealed to its
// owner alone; CLEANUP is the complete return vector together with the turn's noble,
// chosen after the actual draw. A decision with exactly one legal choice is applied
// without a policy call. `action_tree` (splendor/action_tree.hpp) groups a decision's
// choices into families, intents and parameters.
enum class DecisionPhase : std::uint8_t { Main, Cleanup };

// `main` or `cleanup`.
std::string_view decision_phase_name(DecisionPhase phase);

// The draw a MAIN primary owes before its cleanup: the public refill of market slot
// `slot` of `tier`, or the blind draw of `tier`'s top card into the actor's reserve
// slot `slot`.
enum class DrawKind : std::uint8_t { Refill, BlindReserve };

struct OwedDraw {
    DrawKind kind{};
    std::uint8_t tier{};
    // A refill's market slot within the tier; a blind reservation's reserve slot.
    std::uint8_t slot{};
    // The seat whose reservation the draw fills; unused by a refill. Named rather than
    // read from the acting seat because the draw may resolve after the turn completed.
    std::uint8_t owner{};
    bool operator==(const OwedDraw&) const = default;
};

// A state at which the acting player chooses. A MAIN state is a stable turn
// start. A CLEANUP state is the actor's post-primary, post-refill holding: it may
// hold up to thirteen tokens and a target prestige whose endgame trigger is not
// yet recorded, owes no draw, and offers more than one joint cleanup.
struct Decision {
    State state;
    DecisionPhase phase{DecisionPhase::Main};
    bool operator==(const Decision&) const = default;
};

// A seat's view of a decision: `observe(decision.state, observer)` with its phase.
// Only `observe` and `reveal` construct one, so a boundary that takes a view (features,
// evaluators, search roots, leaf policies, records, boards) cannot be handed knowledge its
// observer lacks unless its caller chose `reveal`. The decision's actor need not be the
// observer; an authoritative decision for the actor is one whose observer is the actor.
//
// A view of a decision its observer already sees whole (`observed_by`) refers to that
// decision instead of copying it, so it must not outlive it. A view owns its decision
// only when it hides another seat's concealed identities (the projection) or was
// observed from a temporary (moved in). A holder that must outlive an lvalue source
// keeps `decision()` by value.
class PlayerView {
public:
    const Decision& decision() const noexcept { return owned_ ? *owned_ : *source_; }
    const State& state() const noexcept { return decision().state; }
    DecisionPhase phase() const noexcept { return decision().phase; }
    std::uint8_t observer() const noexcept { return observer_; }
    std::uint8_t actor() const noexcept { return state().current_player; }
    bool acting() const noexcept { return observer_ == actor(); }
    bool operator==(const PlayerView& other) const {
        return observer_ == other.observer_ && decision() == other.decision();
    }

private:
    friend PlayerView observe(const Decision& decision, std::uint8_t observer);
    friend PlayerView observe(Decision&& decision, std::uint8_t observer);
    friend PlayerView reveal(const Decision& decision);
    friend PlayerView reveal(Decision&& decision);
    PlayerView(const Decision* source, std::optional<Decision> owned, const std::uint8_t observer)
        : source_(source), owned_(std::move(owned)), observer_(observer) {}

    const Decision* source_;
    std::optional<Decision> owned_;
    std::uint8_t observer_{};
};

PlayerView observe(const Decision& decision, std::uint8_t observer);
PlayerView observe(Decision&& decision, std::uint8_t observer);

// `observe` of the decision's own actor: the view every policy, evaluator and record
// of that decision uses.
inline PlayerView observe_actor(const Decision& decision) {
    return observe(decision, decision.state.current_player);
}
inline PlayerView observe_actor(Decision&& decision) {
    const std::uint8_t actor = decision.state.current_player;
    return observe(std::move(decision), actor);
}

// The actor's view of an omniscient decision with every seat's concealed identity kept:
// the environment's ground truth about the present, never the deck order or a future
// draw. It exists for a training-time critic that may condition on hidden state (a
// centralized value baseline); no policy, evaluator, search root, record or board takes
// one, so a caller of `reveal` must not inform any seat's play. Throws unless
// `omniscient(decision.state)`.
PlayerView reveal(const Decision& decision);
PlayerView reveal(Decision&& decision);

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

ValidationResult validate_decision(
    const Decision& decision,
    std::uint32_t max_game_plies,
    const Catalog& catalog);

// The decision's legal choices in ascending `choice_key` order; never empty.
std::vector<TurnChoice> decision_choices(
    const Decision& decision,
    std::uint32_t max_game_plies,
    const Catalog& catalog);

// A MAIN choice applied up to its draw.
struct MainOutcome {
    // After the primary effect; an owed market slot is still vacant, an owed blind
    // reservation holds no identity yet.
    State state;
    // The draw still owed. An ending turn leaves a public refill undrawn (no terminal
    // fact or seat's knowledge reads it) but still owes a blind reservation's draw: the
    // owner's world must name the card, so `resolve_main` places it into the final state.
    std::optional<OwedDraw> draw;
    // The owed tier's unknown cards as `state` knows them, in ascending order, each
    // equiprobable: the physical deck of a complete world, or the marginal law of a
    // seat's view.
    CardSet outcome_card_ids;
    // How many joint cleanups follow; the set does not depend on the drawn card.
    std::size_t cleanup_count{};
    // The only cleanup when `cleanup_count` is one, which no decision exposes.
    std::array<std::uint8_t, kTokenColorCount> forced_return{};
    std::optional<std::uint8_t> forced_noble;
    // Set when the forced cleanup ends the game: the turn is adjudicated and `state` is
    // final up to the owed draw.
    std::optional<TerminalFacts> terminal;

    bool awaiting_draw() const noexcept { return draw.has_value(); }
};

// The next decision after a completed step: the same actor's CLEANUP, or the next
// actor's MAIN. With terminal facts, `decision.state` is the final, complete state.
struct TurnStep {
    Decision decision;
    std::optional<TerminalFacts> terminal;
};

// `choice` must be one of `decision_choices(decision)` for this MAIN decision.
MainOutcome apply_main(
    const Decision& decision,
    const TurnChoice& choice,
    std::uint32_t max_game_plies,
    const Catalog& catalog);

// Places `drawn_card`, required exactly when a draw is owed -- in the vacated market
// slot, or as the identity of the blind reservation -- then exposes the CLEANUP
// decision when several cleanups are legal, or applies the only one and completes
// the turn. A consumed outcome lends its state to the step instead of copying it.
TurnStep resolve_main(
    const MainOutcome& outcome,
    std::optional<std::uint16_t> drawn_card,
    std::uint32_t max_game_plies,
    const Catalog& catalog);
TurnStep resolve_main(
    MainOutcome&& outcome,
    std::optional<std::uint16_t> drawn_card,
    std::uint32_t max_game_plies,
    const Catalog& catalog);

// `choice` must be one of `decision_choices(decision)` for this CLEANUP decision:
// return, then the noble, then end-of-turn adjudication and one actor transition.
TurnStep apply_cleanup(
    const Decision& decision,
    const TurnChoice& choice,
    std::uint32_t max_game_plies,
    const Catalog& catalog);

// The choice of `choices` whose `choice_key` is `action_key`; rejects any other key.
const TurnChoice& find_choice(
    const std::vector<TurnChoice>& choices,
    std::string_view action_key);

}  // namespace splendor
