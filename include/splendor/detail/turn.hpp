#pragma once

#include "splendor/turn.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Within-turn primitives of the staged-action turn. Each applies or enumerates exactly
// one consequence of a turn, so every caller of a consequence shares its one
// implementation.
namespace splendor::detail {

using TokenCounts = std::array<int, kTokenColorCount>;

// One take's net token delta in gain/give normal form.
using TokenDelta = std::array<std::int8_t, kTokenColorCount>;

// The visible noble slots the supplied bonuses qualify for.
inline SlotMask eligible_noble_mask(
    const State& state,
    const Catalog& catalog,
    const std::array<std::uint8_t, kGemColorCount>& bonuses) {
    SlotMask mask = 0;
    for (std::size_t slot = 0; slot < state.noble_ids.size(); ++slot) {
        if (!state.noble_ids[slot]) continue;
        const Noble& noble = catalog.noble(*state.noble_ids[slot]);
        bool eligible = true;
        for (std::size_t color = 0; color < kGemColorCount; ++color) {
            eligible = eligible && bonuses[color] >= noble.requirements[color];
        }
        if (eligible) mask = static_cast<SlotMask>(mask | (1U << slot));
    }
    return mask;
}

// Complete return vectors that bring the holding back to ten tokens, or one
// empty vector when the take leaves no excess.
void discard_variants(
    const PlayerState& player,
    const TokenCounts& take,
    std::vector<TokenCounts>& out);

// Every official token take of the state's current actor before any return, written over
// `takes`: three distinct available colours (all of them, never fewer, when fewer than
// three are available), or two of one colour with at least four in the bank.
void token_takes(const State& state, std::vector<TokenCounts>& takes);

// Moves `delta` between the bank and `seat`'s holding; token movement is always paired
// with the bank, so conservation has one authority.
void apply_token_delta(
    State& state,
    std::uint8_t seat,
    const std::array<std::int8_t, kTokenColorCount>& delta);

// Moves `payment` from `seat`'s holding to the bank.
void apply_payment(
    State& state,
    std::uint8_t seat,
    const std::array<std::uint8_t, kTokenColorCount>& payment);

// Grants `seat` the noble of visible slot `chosen_slot`, when one is chosen.
void claim_noble(
    State& state,
    const Catalog& catalog,
    std::uint8_t seat,
    std::optional<std::uint8_t> chosen_slot);

std::optional<std::uint8_t> first_empty_reserve(const PlayerState& player);

// Applies a primary effect for the state's current actor: its token movement, its
// reservation or purchase, and the permanent bonus and prestige a purchase grants.
// Returns the draw the primary owes: the vacated market slot of a tier that still has
// cards, or the blind reservation awaiting its identity.
std::optional<OwedDraw> apply_primary_effect(
    State& state,
    const Catalog& catalog,
    const Primary& primary);
std::optional<OwedDraw> apply_primary_effect(
    State& state,
    const Catalog& catalog,
    TurnChoice choice);

// Places the drawn card where the draw is owed -- the market slot, or the identity of
// the actor's blind reservation -- and removes it from the unknown set in the same
// step, so no observation sees one without the other.
void place_draw(
    State& state,
    const Catalog& catalog,
    const OwedDraw& owed,
    std::uint16_t card_id);

// End-of-turn adjudication: the endgame trigger, the ply, the one actor
// transition, and the terminal facts they imply.
std::optional<TerminalFacts> finish_turn_state(
    State& state,
    std::uint32_t max_game_plies);

// How many joint cleanups the actor's holding allows, without building them, and, when
// exactly one is legal, that forced cleanup's return and noble.
struct CleanupSupport {
    std::size_t count{};
    std::array<std::uint8_t, kTokenColorCount> forced_return{};
    std::optional<std::uint8_t> forced_noble;
};
CleanupSupport cleanup_support(const State& state, const Catalog& catalog);

// Fills `choices` with `decision_choices(decision)` for a decision already known valid,
// such as one a transition produced: no validation is repeated. Choices already in
// `choices` are overwritten in place, so a recycled set refills without allocating.
void legal_choices(
    const Decision& decision,
    const Catalog& catalog,
    std::vector<TurnChoice>& choices);

}  // namespace splendor::detail
