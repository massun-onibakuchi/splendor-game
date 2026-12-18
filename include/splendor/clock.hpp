#pragma once

#include "splendor/state.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace splendor {

// One positive allowance per seat: fresh each turn, or a bank without increment.
enum class ClockKind : std::uint8_t { Turn, Bank };

struct TimeControl {
    ClockKind kind{};
    std::vector<std::uint64_t> allowance_ms;
    // Empty means flag-only for Turn. Bank always forfeits.
    std::vector<bool> forfeit_on_timeout{};
    bool operator==(const TimeControl&) const = default;
};

ValidationResult validate_time_control(const TimeControl& control);

// Caller supplies monotonic milliseconds. MAIN and CLEANUP share time at one ply.
class GameClock {
public:
    explicit GameClock(TimeControl control);

    // Resume this ply without resetting; a new ply closes and charges the previous turn.
    void run(std::uint8_t seat, std::uint32_t game_ply, double now_ms);
    void stop(double now_ms);
    // Renew a stopped turn at a new decision, without resetting use. Not for banks.
    void renew_turn_allowance();
    // Restore cumulative use at a logged decision, staying stopped.
    void record(std::uint8_t seat, std::uint32_t game_ply, std::uint64_t used_ms);

    const TimeControl& control() const noexcept { return control_; }
    bool running() const noexcept { return since_.has_value(); }
    // No seat before the first turn.
    std::optional<std::uint8_t> actor() const noexcept { return actor_; }
    std::int64_t used_ms(double now_ms) const;
    // Cumulative deadline since turn start.
    std::int64_t limit_ms() const;
    bool expired(double now_ms) const;
    bool loses_on_time(std::uint8_t seat) const;
    // Remaining time for this turn, or the seat's next turn.
    std::int64_t remaining_ms(std::uint8_t seat, double now_ms) const;
    // Earlier turns completed by the current seat, since setup.
    std::uint32_t own_turns() const;

private:
    std::uint8_t require_actor() const;
    double used(double now_ms) const;

    TimeControl control_;
    // Turn deadlines include pre-renewal use; banks exclude ended turns.
    std::vector<double> limits_;
    std::optional<std::uint8_t> actor_;
    std::uint32_t game_ply_{};
    double used_{};
    std::optional<double> since_;
};

}  // namespace splendor
