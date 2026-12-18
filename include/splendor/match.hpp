#pragma once

#include "splendor/clock.hpp"
#include "splendor/json.hpp"
#include "splendor/terminal.hpp"

#include <string_view>

namespace splendor {

// Stable result codes.
enum class MatchTermination : std::uint8_t {
    TargetScoreEqualTurns = 0,
    MaxGamePlies = 1,
    Timeout = 2,
};

// Timeout awards every other seat a win. Arrays have player_count entries.
struct MatchResult {
    MatchTermination reason{};
    std::uint8_t player_count{};
    SeatMask winners{};
    std::array<std::uint16_t, kMaxPlayers> final_prestige{};
    std::array<std::uint8_t, kMaxPlayers> purchased_cards{};
    std::optional<std::uint8_t> timed_out_seat;
    bool operator==(const MatchResult&) const = default;
};

std::string_view match_termination_name(MatchTermination reason);
MatchResult match_result(const TerminalFacts& terminal);
MatchResult timeout_result(const State& state, std::uint8_t loser);
// `{reason, winners, final_prestige, purchased_cards, timed_out_seat}` over the seated seats.
Json match_result_json(const MatchResult& result);
// Read-only; clock must match the pending decision.
std::optional<MatchResult> adjudicate_timeout(
    const GameClock& clock, const State& state, double now_ms);

inline std::array<double, kMaxPlayers> match_utilities(const MatchResult& result) {
    return seat_utilities(result.player_count, result.winners);
}

// Rating places, 1 for the winners: one more than the seats finishing ahead under the outcome
// law. Cap-only termination ties every seat; a timed-out seat finishes last. Unseated are 0.
std::array<std::uint8_t, kMaxPlayers> match_placements(const MatchResult& result);

}  // namespace splendor
