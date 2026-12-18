#include "splendor/clock.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <stdexcept>

namespace {

splendor::TimeControl bank(const std::uint64_t milliseconds) {
    return {splendor::ClockKind::Bank, {milliseconds, milliseconds}};
}

}  // namespace

// MAIN and CLEANUP share charged time; pausing freezes it before bank debit.
TEST(GameClockTest, BankChargesEachEndedTurnToItsSeat) {
    splendor::GameClock clock(bank(60'000));
    clock.run(0, 0, 1'000.0);
    clock.stop(4'000.0);  // MAIN
    clock.run(0, 0, 9'000.0);
    EXPECT_EQ(clock.used_ms(10'000.0), 4'000);
    EXPECT_EQ(clock.limit_ms(), 60'000);
    clock.stop(11'000.0);  // Pause
    EXPECT_EQ(clock.remaining_ms(0, 50'000.0), 55'000);
    EXPECT_EQ(clock.remaining_ms(1, 50'000.0), 60'000);

    clock.run(1, 1, 12'000.0);
    EXPECT_EQ(clock.remaining_ms(0, 13'000.0), 55'000);
    EXPECT_EQ(clock.remaining_ms(1, 13'000.0), 59'000);
    clock.run(0, 2, 22'000.0);  // Switch from seat 1.
    EXPECT_EQ(clock.remaining_ms(1, 22'000.0), 50'000);
    EXPECT_EQ(clock.limit_ms(), 55'000);
    EXPECT_FALSE(clock.expired(76'999.0));
    EXPECT_TRUE(clock.expired(77'000.0));
}

TEST(GameClockTest, TurnAllowanceIsFreshEveryTurn) {
    splendor::GameClock clock({splendor::ClockKind::Turn, {120'000, 10'000}});
    clock.run(1, 0, 0.0);
    EXPECT_TRUE(clock.expired(10'000.0));
    clock.run(0, 1, 15'000.0);
    clock.run(1, 2, 20'000.0);
    EXPECT_EQ(clock.limit_ms(), 10'000);
    EXPECT_EQ(clock.remaining_ms(1, 21'000.0), 9'000);
    EXPECT_EQ(clock.remaining_ms(0, 21'000.0), 120'000);
    EXPECT_FALSE(clock.expired(29'999.0));
}

TEST(GameClockTest, RenewalPreservesLoggedTimeButNeverRefillsABank) {
    splendor::GameClock clock({splendor::ClockKind::Turn, {1000, 2000}});
    clock.run(0, 0, 0);
    EXPECT_THROW(clock.renew_turn_allowance(), std::logic_error);
    clock.stop(1100);
    clock.renew_turn_allowance();
    clock.run(0, 0, 1200);
    EXPECT_EQ(clock.used_ms(1400), 1300);
    EXPECT_EQ(clock.remaining_ms(0, 1400), 800);
    clock.run(1, 1, 1400);
    EXPECT_EQ(clock.remaining_ms(0, 1400), 1000);
    splendor::GameClock timed(bank(1000));
    timed.record(0, 0, 900);
    EXPECT_THROW(timed.renew_turn_allowance(), std::logic_error);
    EXPECT_EQ(timed.remaining_ms(0, 0), 100);
}

// Replay turn-cumulative use to reconstruct live banks.
TEST(GameClockTest, RecordedDecisionsRebuildTheBanks) {
    splendor::GameClock live(bank(60'000));
    live.run(0, 0, 0.0);
    live.stop(2'500.0);  // MAIN
    live.run(0, 0, 3'000.0);
    live.stop(4'000.0);  // CLEANUP
    live.run(1, 1, 4'000.0);
    live.stop(9'000.0);
    live.run(0, 2, 9'000.0);
    live.stop(9'000.0);

    splendor::GameClock replayed(bank(60'000));
    replayed.record(0, 0, 2'500);
    replayed.record(0, 0, 3'500);
    replayed.record(1, 1, 5'000);
    replayed.run(0, 2, 0.0);
    replayed.stop(0.0);
    for (std::uint8_t seat = 0; seat < 2; ++seat) {
        EXPECT_EQ(replayed.remaining_ms(seat, 0.0), live.remaining_ms(seat, 9'000.0));
    }
    EXPECT_THROW(replayed.record(1, 2, 0), std::logic_error);
}

TEST(GameClockTest, RejectsInvalidTimeControlsAndTurns) {
    EXPECT_THROW(splendor::GameClock(bank(0)), std::invalid_argument);
    EXPECT_THROW(
        splendor::GameClock({splendor::ClockKind::Bank, {60'000}}), std::invalid_argument);
    splendor::GameClock clock(bank(60'000));
    EXPECT_THROW(clock.own_turns(), std::logic_error);
    clock.run(0, 0, 0.0);
    EXPECT_THROW(clock.run(1, 0, 1.0), std::logic_error);
    EXPECT_THROW(clock.record(0, 1, 0), std::logic_error);
}
