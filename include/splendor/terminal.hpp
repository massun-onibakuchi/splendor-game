#pragma once

#include "splendor/state.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace splendor {

enum class TerminalReason : std::uint8_t { TargetScoreEqualTurns = 0, MaxGamePlies = 1 };

// Winners: most prestige, then fewest purchases; no winners at cap-only termination.
struct TerminalFacts {
    TerminalReason reason{};
    std::uint8_t player_count{};
    SeatMask winners{};
    std::array<std::uint16_t, kMaxPlayers> final_prestige{};
    std::array<std::uint8_t, kMaxPlayers> purchased_cards{};
    bool operator==(const TerminalFacts&) const = default;
};

// Absent for shared or no winner.
std::optional<std::uint8_t> sole_winner(SeatMask winners) noexcept;

// Equal-turn termination beats a simultaneous ply cap.
std::optional<TerminalFacts> terminal_facts(
    const State& state,
    std::uint32_t max_game_plies);

// Utility (N*r_i - 1)/(N - 1) from win share; zero for cap-only or unseated.
std::array<double, kMaxPlayers> seat_utilities(std::uint8_t player_count, SeatMask winners);

inline std::array<double, kMaxPlayers> terminal_utilities(const TerminalFacts& terminal) {
    return seat_utilities(terminal.player_count, terminal.winners);
}

}  // namespace splendor
