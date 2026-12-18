#include "splendor/referee.hpp"
#include "splendor/seed.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace splendor;
using Places = std::array<std::uint8_t, kMaxPlayers>;

const Catalog& catalog() {
    static const Catalog loaded = Catalog::load(SPLENDOR_GAME_CATALOG);
    return loaded;
}

GameSetup setup(const std::uint8_t players, const std::uint64_t game) {
    return {players, 400, derive64(game, "setup"), derive64(game, "episode")};
}

// A seeded legal key for the pending decision.
std::string pick(const Referee& referee) {
    const TurnEpisode& episode = referee.episode();
    const auto& choices = episode.legal_choices();
    return choice_key(choices[derive64(episode.decision_seed(), "pick") % choices.size()]);
}

// The pending actor decides every `step_ms`; returns the time of the last decision.
double play(Referee& referee, const std::size_t decisions, double now_ms, const double step_ms) {
    for (std::size_t made = 0; made < decisions && !referee.finished(); ++made) {
        now_ms += step_ms;
        const std::optional<Refusal> refusal =
            referee.submit(referee.episode().current_player(), referee.decision(), pick(referee), now_ms);
        EXPECT_FALSE(refusal) << refusal_name(*refusal);
    }
    return now_ms;
}

Json& member(Json& object, const std::string_view key) {
    for (auto& [name, value] : object.as_object("object")) {
        if (name == key) return value;
    }
    throw std::logic_error("missing member");
}

// The record restores the same game, eliminations, clock and result, stopped.
void expect_restores(const Referee& played, const double now_ms) {
    const Json record = played.record(now_ms);
    const std::unique_ptr<Referee> restored = Referee::restore(catalog(), Json::parse(record.dump()));
    EXPECT_FALSE(restored->running());
    EXPECT_EQ(restored->record(), record);
    EXPECT_EQ(restored->episode().world(), played.episode().world());
    EXPECT_EQ(restored->episode().legal_choices(), played.episode().legal_choices());
    EXPECT_EQ(restored->eliminations(), played.eliminations());
    EXPECT_EQ(restored->result(), played.result());
    if (played.clock()) {
        for (std::uint8_t seat = 0; seat < played.episode().player_count(); ++seat) {
            EXPECT_EQ(restored->clock()->remaining_ms(seat, now_ms), played.clock()->remaining_ms(seat, now_ms));
        }
    }
}

TEST(Referee, RecordsRestoreTheGameAndItsClock) {
    for (const std::uint8_t players : {2, 3, 4}) {
        for (const bool timed : {false, true}) {
            const std::optional<TimeControl> control =
                timed ? std::optional<TimeControl>(TimeControl{600'000, 2'000}) : std::nullopt;
            Referee referee(catalog(), setup(players, players), control);
            referee.run(0.0);
            double now = play(referee, 25, 0.0, 333.3);
            ASSERT_FALSE(referee.finished());
            expect_restores(referee, now + 150.6);
            now = play(referee, 10'000, now, 7.0);
            ASSERT_TRUE(referee.finished());
            expect_restores(referee, now);
        }
    }
}

// Time comes first: a late key is refused and its seat eliminated, yet the game goes on with that
// seat's decisions submitted for it, and the eliminated seat places last.
TEST(Referee, TimeoutsEliminateBeforeAnyKeyAndPlayGoesOn) {
    Referee referee(catalog(), setup(3, 7), TimeControl{1'000, 500});
    referee.run(0.0);
    const std::uint8_t late = referee.episode().current_player();
    const std::string key = pick(referee);
    EXPECT_EQ(referee.submit(late, 0, key, 1'500.0), Refusal::TimedOut);
    EXPECT_TRUE(referee.eliminated(late));
    EXPECT_EQ(referee.decision(), 0U);
    EXPECT_EQ(referee.eliminations(),
              (std::vector<Elimination>{{late, EliminationCause::Timeout, 0, 1'500}}));
    // Who decides for an eliminated seat is the arena's call; its clock eliminates no more.
    EXPECT_FALSE(referee.adjudicate(9'000.0));
    EXPECT_FALSE(referee.submit(late, 0, key, 9'000.0));
    EXPECT_TRUE(referee.overtime(0));
    const double now = play(referee, 10'000, 9'000.0, 1.0);
    ASSERT_TRUE(referee.finished());
    EXPECT_EQ(referee.result()->eliminated[late], 1);
    EXPECT_EQ(match_placements(*referee.result())[late], 3);
    expect_restores(referee, now);
    EXPECT_EQ(referee.submit(late, referee.decision(), key, now), Refusal::Finished);
    EXPECT_FALSE(referee.forfeit(late, now));
}

TEST(Referee, AnArenaEndsADuelOnItsStandings) {
    Referee referee(catalog(), setup(2, 3), TimeControl{1'000, 0});
    referee.run(0.0);
    const double now = play(referee, 6, 0.0, 10.0);
    const std::uint8_t actor = referee.episode().current_player();
    EXPECT_FALSE(referee.adjudicate(now + 500.0));
    EXPECT_TRUE(referee.adjudicate(now + 5'000.0));
    referee.end(now + 5'000.0);
    ASSERT_TRUE(referee.finished());
    EXPECT_EQ(referee.result()->reason, MatchTermination::Ended);
    Places expected{};
    expected[actor] = 2;
    expected[1 - actor] = 1;
    EXPECT_EQ(match_placements(*referee.result()), expected);
    expect_restores(referee, now + 5'000.0);
    EXPECT_THROW(referee.end(now + 6'000.0), std::logic_error);
    EXPECT_THROW(referee.run(now + 6'000.0), std::logic_error);
}

// An early end adjudicates time first, so a record whose pending time passed the deadline without
// a timeout does not restore; a referee that never ran restores as it stands.
TEST(Referee, EarlyEndsAndUnstartedClocksRestoreAsPlayed) {
    Referee referee(catalog(), setup(2, 4), TimeControl{1'000, 500});
    EXPECT_EQ(referee.clock()->remaining_ms(referee.episode().current_player(), 0.0), 1'500);
    expect_restores(referee, 0.0);
    referee.run(0.0);
    referee.end(500.0);
    expect_restores(referee, 500.0);
    Json late = referee.record();
    late.set("pending_elapsed_ms", Json(std::uint64_t{1'500}));
    EXPECT_THROW(Referee::restore(catalog(), late), std::invalid_argument);
}

TEST(Referee, RefusalsChangeNothing) {
    Referee referee(catalog(), setup(2, 5), TimeControl{60'000, 1'000});
    const std::uint8_t actor = referee.episode().current_player();
    const std::string key = pick(referee);
    EXPECT_EQ(referee.submit(actor, 0, key, 0.0), Refusal::Stopped);
    referee.run(0.0);
    const Json before = referee.record(10.0);
    EXPECT_EQ(referee.submit(actor, 1, key, 10.0), Refusal::StaleDecision);
    EXPECT_EQ(referee.submit(static_cast<std::uint8_t>(1 - actor), 0, key, 10.0), Refusal::NotActor);
    EXPECT_EQ(referee.submit(actor, 0, "main|pass_forced", 10.0), Refusal::IllegalKey);
    EXPECT_EQ(referee.submit_index(actor, 0, 10'000, 10.0), Refusal::IllegalKey);
    EXPECT_EQ(referee.record(10.0), before);
    EXPECT_THROW(referee.submit(7, 0, key, 10.0), std::invalid_argument);
    EXPECT_FALSE(referee.submit(actor, 0, key, 10.0));
    EXPECT_EQ(referee.decision(), 1U);
    EXPECT_EQ(referee.elapsed_ms(0), 10);
}

TEST(Referee, FlagMarksLateDecisionsWithoutEliminating) {
    Referee referee(catalog(), setup(2, 9), TimeControl{100, 0, TimeoutRule::Flag});
    referee.run(0.0);
    const std::uint8_t actor = referee.episode().current_player();
    EXPECT_FALSE(referee.adjudicate(5'000.0));
    EXPECT_FALSE(referee.submit(actor, 0, pick(referee), 5'000.0));
    EXPECT_TRUE(referee.overtime(0));
    EXPECT_EQ(referee.elapsed_ms(0), 5'000);
    EXPECT_TRUE(referee.eliminations().empty());
    expect_restores(referee, 5'000.0);
}

// Any seat still in play can forfeit, once; a seat out of time has timed out before it can.
TEST(Referee, ForfeitsEliminateSeatsStillInPlay) {
    Referee referee(catalog(), setup(4, 11), TimeControl{1'000, 1'000});
    referee.run(0.0);
    const std::uint8_t actor = referee.episode().current_player();
    const auto waiting = static_cast<std::uint8_t>((actor + 2) % 4);
    EXPECT_TRUE(referee.forfeit(waiting, 400.0));
    EXPECT_FALSE(referee.forfeit(waiting, 450.0));
    EXPECT_TRUE(referee.forfeit(actor, 500.0));
    EXPECT_EQ(referee.eliminations(), (std::vector<Elimination>{
        {waiting, EliminationCause::Forfeit, 0, std::nullopt}, {actor, EliminationCause::Forfeit, 0, 500}}));
    const double now = 600.0;
    while (referee.episode().current_player() == actor) {
        EXPECT_FALSE(referee.submit(actor, referee.decision(), pick(referee), now));
    }
    const std::uint8_t next = referee.episode().current_player();
    const std::size_t pending = referee.decision();
    EXPECT_FALSE(referee.forfeit(next, now + 3'000.0));
    EXPECT_EQ(referee.eliminations().back(), (Elimination{next, EliminationCause::Timeout, pending, 3'000}));
    expect_restores(referee, now + 3'000.0);
    referee.end(now + 3'000.0);
    Places expected{1, 1, 1, 1};
    expected[waiting] = 4;
    expected[actor] = 3;
    expected[next] = 2;
    EXPECT_EQ(match_placements(*referee.result()), expected);
    expect_restores(referee, now + 3'000.0);
}

TEST(Referee, RestoreRejectsWhatTheGameDidNotPlay) {
    Referee referee(catalog(), setup(3, 13), TimeControl{1'000, 500});
    referee.run(0.0);
    const double now = play(referee, 12, 0.0, 100.0);
    ASSERT_TRUE(referee.adjudicate(now + 60'000.0));
    const Json record = referee.record(now + 60'000.0);
    ASSERT_NO_THROW(Referee::restore(catalog(), record));
    const auto rejected = [&](const auto& edit) {
        Json tampered = record;
        edit(tampered);
        EXPECT_THROW(Referee::restore(catalog(), tampered), std::invalid_argument);
    };
    rejected([](Json& r) { member(r, "catalog").set("payload_sha256", Json(std::string(64, '0'))); });
    rejected([](Json& r) { r.set("seed_contract", Json("another-seed-namespace")); });
    rejected([](Json& r) { r.set("setup_seed", Json("03")); });
    rejected([](Json& r) { r.set("annotations", Json::array()); });
    rejected([](Json& r) { member(r, "decisions").as_array("decisions")[3] = Json("main|pass_forced"); });
    rejected([](Json& r) { member(r, "elapsed_ms").as_array("elapsed_ms").pop_back(); });
    // A seat still in play decided after its deadline.
    rejected([](Json& r) { member(r, "elapsed_ms").as_array("elapsed_ms")[4] = Json(600'000); });
    // The timeout came before its deadline, or claims to be a forfeit.
    rejected([](Json& r) { member(member(r, "eliminations").as_array("eliminations")[0], "elapsed_ms") = Json(1); });
    rejected([](Json& r) { member(r, "eliminations").as_array("eliminations")[0].set("cause", Json("forfeit")); });
    rejected([](Json& r) { r.set("pending_elapsed_ms", Json()); });
    rejected([](Json& r) { r.set("time_control", Json()); });
    rejected([](Json& r) { r.set("result", match_result_json(MatchResult{MatchTermination::Ended, 3, {}, {}, {}})); });
}

}  // namespace
