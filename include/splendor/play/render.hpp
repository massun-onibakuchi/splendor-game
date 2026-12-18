#pragma once

#include "splendor/match.hpp"
#include "splendor/turn.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace splendor::play {

// Own reserves retain slots; others are canonicalized to hide slot identity.
std::string board_json(
    const PlayerView& view,
    const Catalog& catalog,
    const std::optional<TerminalFacts>& terminal);

// Market slots are tier-major; noble slots resolve against `noble_ids`.
std::string choice_json(
    const TurnChoice& choice,
    std::span<const OptionalCardId> noble_ids);

std::string choices_json(std::span<const TurnChoice> choices, const State& state);

// Pre-return gem takes; empty at CLEANUP.
std::string token_takes_json(const Decision& decision);

// Arrays contain only seated players.
std::string result_json(const MatchResult& result);

// Display records indexed by ID.
std::string catalog_json(const Catalog& catalog);

// Past-tense choice; `noble_ids` come from its decision.
std::string choice_text(
    const TurnChoice& choice,
    const Catalog& catalog,
    std::span<const OptionalCardId> noble_ids);

}  // namespace splendor::play
