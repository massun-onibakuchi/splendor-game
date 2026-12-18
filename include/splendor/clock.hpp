#pragma once

#include "splendor/json.hpp"
#include "splendor/state.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace splendor {

// What running out of time does: eliminates the seat, or only marks its late decision.
enum class TimeoutRule : std::uint8_t { Eliminate, Flag };
std::string_view timeout_rule_name(TimeoutRule rule);

// Fischer time: each seat's bank starts at initial_ms and gains increment_ms when its turn starts.
// MAIN and CLEANUP of one ply are one turn.
struct TimeControl {
    std::uint64_t initial_ms{};
    std::uint64_t increment_ms{};
    TimeoutRule timeout{TimeoutRule::Eliminate};
    bool operator==(const TimeControl&) const = default;
};

ValidationResult validate_time_control(const TimeControl& control);
// `{initial_ms, increment_ms, timeout}`.
Json time_control_json(const TimeControl& control);
TimeControl parse_time_control(const Json& value);

// Caller supplies monotonic milliseconds. Use is whole milliseconds whenever the clock stops, and a
// turn's use is charged when the next turn starts, so a clock rebuilt from recorded uses matches
// the live one.
class GameClock {
public:
    GameClock(const TimeControl& control, std::uint8_t player_count);

    // Resume this ply's turn without resetting it; a new ply closes the previous turn.
    void run(std::uint8_t seat, std::uint32_t game_ply, double now_ms);
    void stop(double now_ms);
    // Restore a turn's cumulative use at a recorded decision, staying stopped.
    void record(std::uint8_t seat, std::uint32_t game_ply, std::uint64_t used_ms);

    const TimeControl& control() const noexcept { return control_; }
    bool running() const noexcept { return since_.has_value(); }
    // No seat before the first turn.
    std::optional<std::uint8_t> actor() const noexcept { return actor_; }
    // This turn's use.
    std::int64_t used_ms(double now_ms) const;
    // This turn's allowance: the seat's bank when the turn started, plus the increment.
    std::int64_t limit_ms() const;
    bool expired(double now_ms) const;
    // Expired under TimeoutRule::Eliminate.
    bool lost_on_time(double now_ms) const;
    // The actor's time left this turn; another seat's bank before its next increment.
    std::int64_t remaining_ms(std::uint8_t seat, double now_ms) const;
    // Earlier turns completed by the current seat, since setup.
    std::uint32_t own_turns() const;

private:
    std::uint8_t require_actor() const;
    double used(double now_ms) const;

    TimeControl control_;
    std::vector<std::int64_t> banks_;
    std::optional<std::uint8_t> actor_;
    std::uint32_t game_ply_{};
    std::int64_t limit_{};
    double used_{};
    std::optional<double> since_;
};

}  // namespace splendor
