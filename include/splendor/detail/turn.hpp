#pragma once

#include "splendor/turn.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace splendor::detail {

using TokenCounts = std::array<int, kTokenColorCount>;

using TokenDelta = std::array<std::int8_t, kTokenColorCount>;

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

// Exact overflow returns, or one empty return.
void discard_variants(
    const PlayerState& player,
    const TokenCounts& take,
    std::vector<TokenCounts>& out);

// Official takes before returns (see staged-actions.md#game-rules).
void token_takes(const State& state, std::vector<TokenCounts>& takes);

// Transfers always pair the holding with the bank.
void apply_token_delta(
    State& state,
    std::uint8_t seat,
    const std::array<std::int8_t, kTokenColorCount>& delta);

void apply_payment(
    State& state,
    std::uint8_t seat,
    const std::array<std::uint8_t, kTokenColorCount>& payment);

void claim_noble(
    State& state,
    const Catalog& catalog,
    std::uint8_t seat,
    std::optional<std::uint8_t> chosen_slot);

std::optional<std::uint8_t> first_empty_reserve(const PlayerState& player);

// Applies the primary and returns its owed refill or blind draw.
std::optional<OwedDraw> apply_primary_effect(
    State& state,
    const Catalog& catalog,
    const Primary& primary);
std::optional<OwedDraw> apply_primary_effect(
    State& state,
    const Catalog& catalog,
    TurnChoice choice);

// Places the card and removes it from unknowns atomically.
void place_draw(
    State& state,
    const Catalog& catalog,
    const OwedDraw& owed,
    std::uint16_t card_id);

// Adjudicate and advance actor once.
std::optional<TerminalFacts> finish_turn_state(
    State& state,
    std::uint32_t max_game_plies);

// Counts cleanups without enumeration; returns the singleton if unique.
struct CleanupSupport {
    std::size_t count{};
    std::array<std::uint8_t, kTokenColorCount> forced_return{};
    std::optional<std::uint8_t> forced_noble;
};
CleanupSupport cleanup_support(const State& state, const Catalog& catalog);

// Refills reusable storage without revalidating an engine decision.
void legal_choices(
    const Decision& decision,
    const Catalog& catalog,
    std::vector<TurnChoice>& choices);

}  // namespace splendor::detail
