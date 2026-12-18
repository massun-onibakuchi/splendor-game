#include "splendor/clock.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace splendor {

namespace {

// Durations stay far inside int64 and exact in double arithmetic.
constexpr unsigned kDurationBits = 40;

std::int64_t whole_ms(const double value) { return std::llround(value); }

}  // namespace

std::string_view timeout_rule_name(const TimeoutRule rule) {
    switch (rule) {
        case TimeoutRule::Eliminate: return "eliminate";
        case TimeoutRule::Flag: return "flag";
    }
    throw std::invalid_argument("unknown timeout rule");
}

ValidationResult validate_time_control(const TimeControl& control) {
    if (control.timeout != TimeoutRule::Eliminate && control.timeout != TimeoutRule::Flag) {
        return ValidationResult{false, "timeout must be eliminate or flag"};
    }
    if ((control.initial_ms >> kDurationBits) != 0 || (control.increment_ms >> kDurationBits) != 0) {
        return ValidationResult{false, "time control durations must be below 2^40 ms"};
    }
    if (control.initial_ms == 0 && control.increment_ms == 0) {
        return ValidationResult{false, "a time control needs initial or increment time"};
    }
    return ValidationResult{true, {}};
}

Json time_control_json(const TimeControl& control) {
    return Json(Json::Object{
        {"initial_ms", Json(control.initial_ms)},
        {"increment_ms", Json(control.increment_ms)},
        {"timeout", Json(timeout_rule_name(control.timeout))},
    });
}

TimeControl parse_time_control(const Json& value) {
    value.closed({"initial_ms", "increment_ms", "timeout"}, "time control");
    TimeControl control{
        value.at("initial_ms").as_uint("initial_ms", kDurationBits),
        value.at("increment_ms").as_uint("increment_ms", kDurationBits),
    };
    const std::string& timeout = value.at("timeout").as_string("timeout");
    if (timeout == timeout_rule_name(TimeoutRule::Flag)) {
        control.timeout = TimeoutRule::Flag;
    } else if (timeout != timeout_rule_name(TimeoutRule::Eliminate)) {
        throw std::invalid_argument("timeout must be eliminate or flag");
    }
    if (const ValidationResult result = validate_time_control(control); !result) {
        throw std::invalid_argument(result.message);
    }
    return control;
}

GameClock::GameClock(const TimeControl& control, const std::uint8_t player_count) : control_(control) {
    if (const ValidationResult result = validate_time_control(control_); !result) {
        throw std::invalid_argument(result.message);
    }
    if (!supported_player_count(player_count)) throw std::invalid_argument("player count is unsupported");
    banks_.assign(player_count, static_cast<std::int64_t>(control_.initial_ms));
}

void GameClock::run(const std::uint8_t seat, const std::uint32_t game_ply, const double now_ms) {
    if (actor_ && game_ply == game_ply_) {
        if (seat != *actor_) throw std::logic_error("a game ply has one acting seat");
        if (!since_) since_ = now_ms;
        return;
    }
    stop(now_ms);
    record(seat, game_ply, 0);
    since_ = now_ms;
}

void GameClock::stop(const double now_ms) {
    if (!since_) return;
    used_ = static_cast<double>(whole_ms(used_ + now_ms - *since_));
    since_.reset();
}

void GameClock::record(
    const std::uint8_t seat, const std::uint32_t game_ply, const std::uint64_t used_ms) {
    if (since_) throw std::logic_error("a running clock cannot adopt a recorded decision");
    if (seat >= banks_.size()) throw std::invalid_argument("clock seat is out of range");
    if ((used_ms >> kDurationBits) != 0) throw std::invalid_argument("turn use must be below 2^40 ms");
    if (actor_ && game_ply == game_ply_) {
        if (seat != *actor_) throw std::logic_error("a game ply has one acting seat");
    } else {
        if (actor_ && game_ply < game_ply_) throw std::logic_error("turns follow play order");
        // The closing turn pays its whole-millisecond use; the next one starts with its increment.
        if (actor_) banks_[*actor_] = limit_ - whole_ms(used_);
        actor_ = seat;
        game_ply_ = game_ply;
        limit_ = banks_[seat] + static_cast<std::int64_t>(control_.increment_ms);
    }
    used_ = static_cast<double>(used_ms);
}

std::uint8_t GameClock::require_actor() const {
    if (!actor_) throw std::logic_error("the clock has not started a turn");
    return *actor_;
}

double GameClock::used(const double now_ms) const {
    return used_ + (since_ ? now_ms - *since_ : 0.0);
}

std::int64_t GameClock::used_ms(const double now_ms) const { return whole_ms(used(now_ms)); }

std::int64_t GameClock::limit_ms() const {
    require_actor();
    return limit_;
}

bool GameClock::expired(const double now_ms) const {
    return actor_ && used_ms(now_ms) >= limit_;
}

bool GameClock::lost_on_time(const double now_ms) const {
    return control_.timeout == TimeoutRule::Eliminate && expired(now_ms);
}

std::int64_t GameClock::remaining_ms(const std::uint8_t seat, const double now_ms) const {
    if (seat >= banks_.size()) throw std::invalid_argument("clock seat is out of range");
    return actor_ == seat ? limit_ - used_ms(now_ms) : banks_[seat];
}

std::uint32_t GameClock::own_turns() const {
    require_actor();
    return game_ply_ / static_cast<std::uint32_t>(banks_.size());
}

}  // namespace splendor
