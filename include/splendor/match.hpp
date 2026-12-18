#pragma once

#include "splendor/json.hpp"
#include "splendor/terminal.hpp"

#include <array>
#include <cstdint>
#include <string_view>

namespace splendor {

// Stable result codes: a terminal position's reason, or a game its referee ended early.
enum class MatchTermination : std::uint8_t {
    TargetScoreEqualTurns = 0,
    MaxGamePlies = 1,
    Ended = 2,
};

std::string_view match_termination_name(MatchTermination reason);
MatchTermination match_termination(TerminalReason reason) noexcept;

// A refereed game's final standings. Arrays have player_count entries.
struct MatchResult {
    MatchTermination reason{};
    std::uint8_t player_count{};
    std::array<std::uint16_t, kMaxPlayers> final_prestige{};
    std::array<std::uint8_t, kMaxPlayers> purchased_cards{};
    // 0 for a seat never eliminated, k for the k-th seat eliminated.
    std::array<std::uint8_t, kMaxPlayers> eliminated{};
    bool operator==(const MatchResult&) const = default;
};

// The standings of `state`, which `reason` ended.
MatchResult match_result(
    const State& state,
    MatchTermination reason,
    const std::array<std::uint8_t, kMaxPlayers>& eliminated);

// Finishing places for ratings, 1 for the best: seats never eliminated ahead of eliminated ones,
// later eliminations ahead of earlier ones. A target finish ranks the seats still playing by more
// prestige, then fewer purchased cards (the official tie-break); the ply cap or an arena's end
// leaves them tied, as an unfinished game is a draw. Equal seats share a place; unseated are 0.
std::array<std::uint8_t, kMaxPlayers> match_placements(const MatchResult& result);

// `{reason, final_prestige, purchased_cards, eliminated, placements}` over the seated seats;
// `eliminated` lists seats in elimination order.
Json match_result_json(const MatchResult& result);

}  // namespace splendor
