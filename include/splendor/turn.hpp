#pragma once

#include "splendor/catalog.hpp"
#include "splendor/choice.hpp"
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

// MAIN → primary → owed draw → CLEANUP → turn end (docs/specs/staged-actions.md).
// Public refill or private blind draw, before cleanup unless ending.
enum class DrawKind : std::uint8_t { Refill, BlindReserve };

struct OwedDraw {
    DrawKind kind{};
    std::uint8_t tier{};
    // A refill's market slot within the tier; a blind reservation's reserve slot.
    std::uint8_t slot{};
    // Reserve owner: the turn may end before the draw resolves.
    std::uint8_t owner{};
    bool operator==(const OwedDraw&) const = default;
};

// MAIN is stable; exposed CLEANUP has multiple choices and no owed draw.
struct Decision {
    State state;
    DecisionPhase phase{DecisionPhase::Main};
    bool operator==(const Decision&) const = default;
};

// Actor and observer may differ. Unprojected lvalues are borrowed; projections and temporaries are owned.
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

// Use for actor-facing inputs.
inline PlayerView observe_actor(const Decision& decision) {
    return observe(decision, decision.state.current_player);
}
inline PlayerView observe_actor(Decision&& decision) {
    const std::uint8_t actor = decision.state.current_player;
    return observe(std::move(decision), actor);
}

// Omniscient present state, training only for actual worlds. No future draws.
PlayerView reveal(const Decision& decision);
PlayerView reveal(Decision&& decision);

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
    // Before the owed draw fills its slot.
    State state;
    // Ending turns skip public refill but still resolve private draws.
    std::optional<OwedDraw> draw;
    // Ascending, equiprobable tier unknowns: physical deck or the seat's marginal law.
    CardSet outcome_card_ids;
    // Cleanup support never depends on the drawn card.
    std::size_t cleanup_count{};
    // Singleton cleanup is not exposed.
    std::array<std::uint8_t, kTokenColorCount> forced_return{};
    std::optional<std::uint8_t> forced_noble;
    // If forced cleanup ends play, state is final except for any owed draw.
    std::optional<TerminalFacts> terminal;

    bool awaiting_draw() const noexcept { return draw.has_value(); }
};

// Same actor's CLEANUP or next actor's MAIN; terminal carries the final state.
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

// Supply a card exactly when owed. Resolve draw before exposing or applying cleanup.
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

// Requires a legal CLEANUP choice; return, claim, adjudicate, advance.
TurnStep apply_cleanup(
    const Decision& decision,
    const TurnChoice& choice,
    std::uint32_t max_game_plies,
    const Catalog& catalog);

}  // namespace splendor
