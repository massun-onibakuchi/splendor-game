#include "splendor/clock.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <stdexcept>

namespace {

using namespace splendor;

// The increment arrives as a turn starts, MAIN and CLEANUP share one turn, pausing freezes use,
// and a turn pays its use when the next turn starts.
TEST(GameClockTest, FischerCreditsEachTurnAndChargesItsUse) {
    GameClock clock({60'000, 5'000}, 2);
    EXPECT_EQ(clock.remaining_ms(0, 0.0), 60'000);
    clock.run(0, 0, 1'000.0);
    EXPECT_EQ(clock.limit_ms(), 65'000);
    clock.stop(4'000.0);  // MAIN
    clock.run(0, 0, 9'000.0);  // CLEANUP
    EXPECT_EQ(clock.used_ms(10'000.0), 4'000);
    EXPECT_EQ(clock.remaining_ms(0, 10'000.0), 61'000);
    clock.stop(11'000.0);  // Pause
    EXPECT_EQ(clock.remaining_ms(0, 50'000.0), 60'000);
    EXPECT_EQ(clock.remaining_ms(1, 50'000.0), 60'000);

    clock.run(1, 1, 12'000.0);
    EXPECT_EQ(clock.remaining_ms(0, 13'000.0), 60'000);
    EXPECT_EQ(clock.remaining_ms(1, 13'000.0), 64'000);
    clock.run(0, 2, 22'000.0);
    EXPECT_EQ(clock.remaining_ms(1, 22'000.0), 55'000);
    EXPECT_EQ(clock.limit_ms(), 65'000);
    EXPECT_EQ(clock.own_turns(), 1U);
    EXPECT_FALSE(clock.expired(86'999.0));
    EXPECT_TRUE(clock.expired(87'000.0));
    EXPECT_TRUE(clock.lost_on_time(87'000.0));
}

// Under the flag rule a late turn overdraws its bank but loses nothing.
TEST(GameClockTest, OnlyTheEliminateRuleLosesOnTime) {
    GameClock clock({100, 0, TimeoutRule::Flag}, 3);
    clock.run(2, 2, 0.0);
    EXPECT_TRUE(clock.expired(100.0));
    EXPECT_FALSE(clock.lost_on_time(100.0));
    clock.run(0, 3, 150.0);
    EXPECT_EQ(clock.remaining_ms(2, 150.0), -50);
}

// Whole-millisecond uses recorded at each decision rebuild the live clock exactly.
TEST(GameClockTest, RecordedUsesRebuildTheLiveClock) {
    const TimeControl control{60'000, 2'000};
    GameClock live(control, 2);
    live.run(0, 0, 0.0);
    live.stop(2'500.4);  // MAIN
    live.run(0, 0, 3'000.0);
    live.stop(4'000.0);  // CLEANUP
    live.run(1, 1, 4'000.0);
    live.stop(9'000.6);
    live.run(0, 2, 9'000.6);
    live.stop(9'000.6);

    GameClock rebuilt(control, 2);
    rebuilt.record(0, 0, 2'500);
    rebuilt.record(0, 0, 3'500);
    rebuilt.record(1, 1, 5'001);
    rebuilt.record(0, 2, 0);
    for (std::uint8_t seat = 0; seat < 2; ++seat) {
        EXPECT_EQ(rebuilt.remaining_ms(seat, 0.0), live.remaining_ms(seat, 9'000.6));
    }
    EXPECT_THROW(rebuilt.record(1, 2, 0), std::logic_error);  // One seat per ply.
    EXPECT_THROW(rebuilt.record(1, 1, 0), std::logic_error);  // Turns follow play order.
}

// A stopped clock holds whole milliseconds, so it keeps time exactly as its restored record does.
TEST(GameClockTest, StoppedUseMatchesItsRecord) {
    GameClock live({1, 0}, 2);
    live.run(0, 0, 0.0);
    live.stop(0.4);
    GameClock rebuilt({1, 0}, 2);
    rebuilt.record(0, 0, static_cast<std::uint64_t>(live.used_ms(0.4)));
    live.run(0, 0, 10.0);
    rebuilt.run(0, 0, 10.0);
    for (const double now : {10.2, 10.6, 11.0}) EXPECT_EQ(live.expired(now), rebuilt.expired(now)) << now;
}

TEST(GameClockTest, TimeControlsCrossJsonOnlyWhenValid) {
    const TimeControl control{300'000, 10'000, TimeoutRule::Flag};
    EXPECT_EQ(parse_time_control(time_control_json(control)), control);
    for (const char* text : {
             R"({"initial_ms":0,"increment_ms":0,"timeout":"eliminate"})",
             R"({"initial_ms":1099511627776,"increment_ms":0,"timeout":"eliminate"})",
             R"({"initial_ms":1000,"increment_ms":0,"timeout":"forfeit"})",
             R"({"initial_ms":1000,"increment_ms":0})",
             R"({"initial_ms":1000,"increment_ms":0,"timeout":"flag","kind":"bank"})"}) {
        EXPECT_THROW(parse_time_control(Json::parse(text)), std::invalid_argument) << text;
    }
    EXPECT_THROW(GameClock({0, 0}, 2), std::invalid_argument);
    EXPECT_THROW(GameClock(control, 5), std::invalid_argument);
    GameClock clock(control, 2);
    EXPECT_THROW(clock.own_turns(), std::logic_error);
    clock.run(0, 0, 0.0);
    EXPECT_THROW(clock.run(1, 0, 1.0), std::logic_error);
    EXPECT_THROW(clock.record(0, 1, 0), std::logic_error);  // Running.
}

}  // namespace
