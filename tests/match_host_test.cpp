#include "splendor/play/match.hpp"
#include "splendor/play/render.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>

namespace {

using namespace splendor;
using namespace splendor::play;

const Catalog& catalog() {
    static const Catalog loaded = Catalog::load(SPLENDOR_GAME_CATALOG);
    return loaded;
}

// Larger tables cap at the same round; D plays only duels.
MatchHost host(const std::uint32_t max_game_plies = 160) {
    MatchHost out{"test-match-log", {},
                  {Actor{"A", "a-id", Json::parse(R"({"label":"A"})"), {2, 3, 4}},
                   Actor{"B", "b-id", Json::parse(R"({"label":"B"})"), {2, 3, 4}},
                   Actor{"D", "d-id", Json::parse(R"({"label":"D"})"), {2}}}};
    for (std::uint8_t seats = 2; seats <= 4; ++seats) {
        out.games[seats] = GameRules{max_game_plies / 2 * seats, Json::parse(R"({"search":"scripted"})")};
    }
    return out;
}

Json agent(const std::string& name, const bool ponder = false) {
    return Json(Json::Object{{"kind", "agent"}, {"actor", name}, {"ponder", ponder}});
}

Json human() { return Json::parse(R"({"kind":"human"})"); }

// Fischer: 5 s added per turn, late decisions only marked.
constexpr const char* kPractice = R"({"initial_ms":0,"increment_ms":5000,"timeout":"flag"})";
constexpr const char* kOneSecond = R"({"initial_ms":1000,"increment_ms":0,"timeout":"eliminate"})";
constexpr const char* kMinute = R"({"initial_ms":60000,"increment_ms":0,"timeout":"eliminate"})";

MatchSettings settings(Json::Array seats, const std::string& time_control = kPractice,
                       const bool show_analysis = true, const MatchHost& offered = host()) {
    return parse_settings(Json(Json::Object{{"seats", Json(std::move(seats))},
                                            {"time_control", Json::parse(time_control)},
                                            {"show_analysis", show_analysis}, {"seed", "1234"}}),
                          offered);
}

Json state(Match& match, const std::uint8_t perspective, const double now) {
    return Json::parse(match.state(perspective, std::nullopt, now));
}

void play_agent_first(Match& match, const double now, const std::string& report = R"({"note":1})") {
    const std::optional<Job> job = match.job();
    ASSERT_TRUE(job && job->kind == JobKind::Move);
    match.play_agent(job->id, 0, report, now);
}

TEST(JsonValue, ParsesAndDumpsExactly) {
    const Json value = Json::parse(R"( {"a":[1,-2,18446744073709551615,0.25,true,null],"s":"q\"\u00e9\n"} )");
    EXPECT_EQ(value.at("a").as_array("a")[2].as_uint("big"), 18446744073709551615ULL);
    EXPECT_EQ(value.at("s").as_string("s"), "q\"\xc3\xa9\n");
    EXPECT_EQ(Json::parse(value.dump()), value);
    EXPECT_EQ(Json::parse(R"({"x":1,"y":2})"), Json::parse(R"({"y":2.0,"x":1})"));
    EXPECT_THROW(Json::parse(R"({"a":1,"a":2})"), std::invalid_argument);
    EXPECT_THROW(Json::parse("[1] 2"), std::invalid_argument);
    EXPECT_THROW(Json::parse("01"), std::invalid_argument);
    EXPECT_THROW(Json(-1).as_uint("x"), std::invalid_argument);
}

TEST(MatchHost, SettingsSeatAnyKindsAtEverySupportedCount) {
    EXPECT_EQ(settings({human(), agent("A")}).seats[0].name, "Human");
    const MatchSettings two_humans = settings({human(), human()});
    EXPECT_EQ(two_humans.seats[1].name, "Human 2");
    const MatchSettings same_actor = settings({agent("A"), human(), agent("A"), agent("B")});
    std::vector<std::string> names;
    for (const Seat& seat : same_actor.seats) names.push_back(seat.name);
    EXPECT_EQ(names, (std::vector<std::string>{"A #1", "Human", "A #2", "B"}));
    EXPECT_EQ(settings({agent("A"), agent("B"), human(), human()}).seats.size(), 4U);
    EXPECT_THROW(settings({human()}), std::invalid_argument);
    EXPECT_THROW(settings({human(), Json::parse(R"({"kind":"robot"})")}), std::invalid_argument);
    EXPECT_THROW(settings({human(), agent("unoffered")}), std::invalid_argument);
    EXPECT_EQ(settings({human(), agent("D")}).seats[1].name, "D");
    EXPECT_THROW(settings({human(), human(), agent("D")}), std::invalid_argument);
    MatchHost duels = host();
    duels.games.erase(3);
    EXPECT_THROW(settings({human(), human(), human()}, kMinute, true, duels), std::invalid_argument);
    EXPECT_THROW(settings({human(), agent("A")}, R"({"initial_ms":0,"increment_ms":0,"timeout":"flag"})"),
                 std::invalid_argument);
    EXPECT_THROW(settings({human(), agent("A")}, R"({"kind":"bank","seconds":60})"), std::invalid_argument);
}

// Archives name files by game id; four 64-hex digests joined would exceed 255 bytes.
TEST(MatchHost, GameIdsStayShortFileNamesThatTellSeatingsApart) {
    MatchHost digests = host();
    digests.actors[0].identity = std::string(64, 'a');
    digests.actors[1].identity = std::string(64, 'b');
    const auto id = [&digests](Json::Array seats) {
        return Match(catalog(), digests, settings(std::move(seats), kPractice, true, digests),
                     1'700'000'000'000ULL).game_id();
    };
    const std::string table = id({agent("A"), agent("A"), agent("A"), agent("B")});
    EXPECT_LE(table.size(), 64U);
    EXPECT_NE(table, id({agent("B"), agent("A"), agent("A"), agent("A")}));
    EXPECT_NE(table, id({agent("A"), agent("A"), agent("A"), human()}));
}

// Humans submit revision-bound keys; agents submit job-bound indexes.
TEST(MatchHost, HumanAndAgentAlternateThroughJobsAndKeys) {
    Match match(catalog(), host(), settings({human(), agent("A")}), 1'700'000'000'000ULL);
    EXPECT_FALSE(match.job());
    EXPECT_FALSE(match.take_unsaved());
    match.start(0);
    EXPECT_TRUE(match.take_unsaved());
    EXPECT_FALSE(match.job());
    Json view = state(match, 0, 10);
    ASSERT_FALSE(view.at("choices").as_array("choices").empty());
    EXPECT_TRUE(state(match, 1, 10).at("choices").as_array("choices").empty());
    const std::string key = view.at("choices").as_array("choices")[0].at("key").as_string("key");
    EXPECT_THROW(match.play(key, 5, 20), std::invalid_argument);  // Stale revision.
    EXPECT_THROW(match.play("not a legal key", 0, 20), std::invalid_argument);
    EXPECT_TRUE(match.clock().running());
    EXPECT_EQ(match.episode().decided(), 0U);
    match.play(key, 0, 20);
    const std::optional<Job> job = match.job();
    ASSERT_TRUE(job);
    EXPECT_EQ(job->kind, JobKind::Move);
    EXPECT_EQ(job->seat, 1);
    match.publish(job->id, R"({"root_visits":3})", 3);
    view = state(match, 0, 30);
    EXPECT_EQ(view.at("thinking").at("live").at("simulations").as_uint("sims"), 3U);
    EXPECT_THROW(match.play(key, 1, 40), std::invalid_argument);  // Agent turn.
    play_agent_first(match, 50);
    view = state(match, 0, 60);
    const Json::Array& log = view.at("log").as_array("log");
    const auto agent_move = std::find_if(log.begin(), log.end(), [](const Json& step) {
        return step.at("actor").as_uint("actor") == 1 && !step.at("forced").as_bool("forced");
    });
    ASSERT_NE(agent_move, log.end());
    EXPECT_EQ(agent_move->at("search").at("simulations").as_uint("sims"), 3U);
    EXPECT_EQ(agent_move->at("search").at("note").as_uint("note"), 1U);
    EXPECT_EQ(view.at("history").as_array("history").size(), 3U);
    EXPECT_EQ(view.at("revision").as_uint("revision"), 2U);
}

TEST(MatchHost, AgentsPlayEachOtherAndTheLogReplays) {
    Match match(catalog(), host(20), settings({agent("A"), agent("B")}), 1'700'000'000'000ULL);
    match.start(0);
    double now = 1;
    while (match.status() == MatchStatus::Running) play_agent_first(match, now++);
    EXPECT_EQ(match.status(), MatchStatus::Finished);
    const Json log = Json::parse(match.archive_log(now));
    const Json& result = log.at("record").at("result");
    EXPECT_EQ(result.at("reason").as_string("reason"), "max_game_plies");
    EXPECT_TRUE(result.at("eliminated").as_array("eliminated").empty());
    const std::unique_ptr<Match> restored = Match::restore(catalog(), host(20), log);
    EXPECT_EQ(restored->status(), MatchStatus::Finished);
    EXPECT_EQ(Json::parse(restored->archive_log(now)), log);
    // First late read must not show later acquisitions.
    const Json reviewed = state(*restored, 1, now);
    bool bought = false;
    for (const Json& frame : reviewed.at("history").as_array("history")) {
        const auto& players = frame.at("board").at("players").as_array("players");
        for (std::size_t seat = 0; seat < players.size(); ++seat) {
            const auto& cards = frame.at("purchases").as_array("purchases")[seat].as_array("cards");
            const auto& nobles = frame.at("nobles").as_array("nobles")[seat].as_array("ids");
            EXPECT_EQ(cards.size(), players[seat].at("purchased_cards").as_uint("count"));
            EXPECT_EQ(nobles.size(), players[seat].at("noble_count").as_uint("count"));
            bought |= !cards.empty();
        }
    }
    EXPECT_TRUE(bought);
    EXPECT_TRUE(restored->take_unsaved());
    restored->analyze(0);
    ASSERT_TRUE(restored->job());
    restored->finish(restored->job()->id, now);
    EXPECT_FALSE(restored->take_unsaved());
    EXPECT_THROW(restored->export_text(2, now), std::invalid_argument);
    EXPECT_THROW(Match::restore(catalog(), host(30), log), std::invalid_argument);
    MatchHost other = host(20);
    other.actors.erase(other.actors.begin() + 1);  // B
    EXPECT_THROW(Match::restore(catalog(), other, log), std::invalid_argument);
    Json reseeded = log;
    reseeded.set("seed", Json("1235"));
    EXPECT_THROW(Match::restore(catalog(), host(20), reseeded), std::invalid_argument);
    Json unreported = log;
    Json reports = log.at("reports");
    reports.as_array("reports").pop_back();
    unreported.set("reports", reports);
    EXPECT_THROW(Match::restore(catalog(), host(20), unreported), std::invalid_argument);
}

// Restore each seat count under its own cap and rules.
TEST(MatchHost, EachSeatCountPlaysUnderItsOwnRules) {
    MatchHost tables = host(20);
    tables.games[3].conditions = Json::parse(R"({"search":"table"})");
    const MatchSettings three =
        settings({agent("A"), agent("B"), agent("A")}, kMinute, true, tables);
    Match match(catalog(), tables, three, 1'700'000'000'000ULL);
    match.start(0);
    double now = 1;
    while (match.status() == MatchStatus::Running) play_agent_first(match, now++);
    const Json log = Json::parse(match.archive_log(now));
    EXPECT_EQ(log.at("record").at("result").at("reason").as_string("reason"), "max_game_plies");
    EXPECT_EQ(log.at("record").at("max_game_plies").as_uint("max_game_plies"), 30U);
    EXPECT_EQ(log.at("conditions"), tables.games[3].conditions);
    EXPECT_EQ(Match::restore(catalog(), tables, log)->status(), MatchStatus::Finished);
    MatchHost recapped = tables;
    recapped.games[3].max_game_plies = 33;
    EXPECT_THROW(Match::restore(catalog(), recapped, log), std::invalid_argument);
    MatchHost duels = tables;
    duels.games.erase(3);
    EXPECT_THROW(Match::restore(catalog(), duels, log), std::invalid_argument);
}

TEST(MatchHost, HumansTakeTurnsFromTheirOwnPerspectives) {
    Match match(catalog(), host(), settings({human(), human()}), 1'700'000'000'000ULL);
    match.start(0);
    for (std::uint64_t revision = 0; revision < 6; ++revision) {
        const std::uint8_t actor = match.episode().current_player();
        const auto other = static_cast<std::uint8_t>(1 - actor);
        EXPECT_TRUE(state(match, other, 1).at("choices").as_array("choices").empty());
        const Json view = state(match, actor, 1);
        match.play(view.at("choices").as_array("choices")[0].at("key").as_string("key"), revision, 2);
        EXPECT_FALSE(match.job());
    }
}

// This host ends the game when a seat runs out of time; that seat places last.
TEST(MatchHost, RunningOutOfTimeEliminatesTheSeatAndEndsTheGame) {
    Match match(catalog(), host(), settings({human(), agent("A")}, kOneSecond), 1'700'000'000'000ULL);
    match.start(0);
    EXPECT_EQ(state(match, 0, 999).at("status").as_string("status"), "running");
    const Json view = state(match, 0, 1000);
    EXPECT_EQ(view.at("status").as_string("status"), "finished");
    EXPECT_EQ(view.at("result").at("reason").as_string("reason"), "ended");
    EXPECT_EQ(view.at("result").at("eliminated"), Json::parse("[0]"));
    EXPECT_EQ(view.at("result").at("placements"), Json::parse("[2,1]"));
}

// Forged timeouts: the recorded use falls short of the deadline, or play went on after it.
TEST(MatchHost, ATimeoutRestoresOnlyFromAnExpiredClockThatEndedTheGame) {
    Match match(catalog(), host(), settings({human(), agent("A")}, kOneSecond), 1'700'000'000'000ULL);
    match.start(0);
    static_cast<void>(match.state(0, std::nullopt, 1000));
    const Json log = Json::parse(match.archive_log(1000));
    ASSERT_EQ(log.at("record").at("result").at("reason").as_string("reason"), "ended");
    EXPECT_EQ(Match::restore(catalog(), host(), log)->status(), MatchStatus::Finished);
    const auto forged = [&](const auto& edit) {
        Json record = log.at("record");
        edit(record);
        Json tampered = log;
        tampered.set("record", record);
        EXPECT_THROW(static_cast<void>(Match::restore(catalog(), host(), tampered)), std::invalid_argument);
    };
    forged([](Json& record) {
        Json eliminations = record.at("eliminations");
        eliminations.as_array("eliminations")[0].set("elapsed_ms", Json(std::uint64_t{10}));
        record.set("eliminations", eliminations);
    });
    forged([](Json& record) { record.set("result", Json()); });
}

TEST(MatchHost, StaleCompletionsCannotExpireTheNextJob) {
    Match match(catalog(), host(), settings({agent("A"), agent("B")}, kOneSecond),
                1'700'000'000'000ULL);
    match.start(0);
    const auto previous = match.job()->id;
    play_agent_first(match, 1);
    const auto current = match.job();
    ASSERT_TRUE(current);
    match.fail(previous, "old failure", 5000);
    match.finish(previous, 5000);
    match.play_agent(previous, 0, "{}", 5000);
    EXPECT_EQ(match.job(), current);
    EXPECT_EQ(match.status(), MatchStatus::Running);
    match.play_agent(current->id, 0, "{}", 5000);
    EXPECT_EQ(match.status(), MatchStatus::Finished);
    EXPECT_EQ(match.episode().decided(), 1U);
}

TEST(MatchHost, AMalformedAgentReportFailsItsSearch) {
    Match match(catalog(), host(), settings({agent("A"), human()}), 1'700'000'000'000ULL);
    match.start(0);
    const std::optional<Job> job = match.job();
    ASSERT_TRUE(job);
    EXPECT_ANY_THROW(match.play_agent(job->id, 0, "[]", 10));
    ASSERT_TRUE(match.job());
    match.fail(job->id, "bad report", 10);
    EXPECT_EQ(match.status(), MatchStatus::Paused);
}

TEST(MatchHost, APausedLogRestartsAtItsPendingDecision) {
    Match match(catalog(), host(), settings({human(), agent("A")}), 1'700'000'000'000ULL);
    match.start(0);
    const std::string key =
        state(match, 0, 0).at("choices").as_array("choices")[0].at("key").as_string("key");
    match.play(key, 0, 1500);
    play_agent_first(match, 2000);
    match.pause(2700);
    const Json log = Json::parse(match.archive_log(2700));
    EXPECT_EQ(log.at("record").at("pending_elapsed_ms").as_uint("pending"), 700U);
    const std::unique_ptr<Match> restored = Match::restore(catalog(), host(), log);
    EXPECT_EQ(restored->status(), MatchStatus::Paused);
    EXPECT_EQ(Json::parse(restored->archive_log(10'000)), log);
    EXPECT_EQ(restored->clock().used_ms(10'000), 700);
    EXPECT_EQ(restored->episode().world(), match.episode().world());
}

// MAIN and CLEANUP share one Fischer turn across pauses and restores; the increment comes once.
TEST(MatchHost, ACleanupContinuesItsTurnAcrossPauseAndRestore) {
    Match match(catalog(), host(), settings({agent("A"), agent("B")},
                                            R"({"initial_ms":10000,"increment_ms":5000,"timeout":"flag"})"),
                1'700'000'000'000ULL);
    match.start(0);
    // Fill both hands to make reserve gold trigger discretionary return.
    double now = 0;
    for (const auto delta : {"1,1,1,0,0,0", "1,1,1,0,0,0", "1,1,1,0,0,0", "1,1,1,0,0,0",
                             "0,0,0,2,0,0", "0,0,0,0,2,0", "0,0,0,1,1,0", "0,0,0,1,1,0"}) {
        const auto& choices = match.episode().legal_choices();
        const auto take = std::find_if(choices.begin(), choices.end(), [&](const TurnChoice& choice) {
            return choice_key(choice).starts_with(std::string("main|take|d=") + delta + "|");
        });
        ASSERT_NE(take, choices.end());
        match.play_agent(match.job()->id, take - choices.begin(), {}, ++now);
    }
    const auto& choices = match.episode().legal_choices();
    const auto reserve = std::find_if(choices.begin(), choices.end(), is_blind_reservation);
    ASSERT_NE(reserve, choices.end());
    now += 5004;
    match.play_agent(match.job()->id, reserve - choices.begin(), {}, now);
    ASSERT_TRUE(match.episode().legal_choices().front().is_cleanup());
    // Four 1 ms turns left 29996 ms; this turn's 5000 ms increment, less 5004 ms of MAIN.
    EXPECT_EQ(match.clock().remaining_ms(0, now), 29'992);
    match.pause(now + 700);
    match.resume(now + 2000);
    EXPECT_EQ(match.clock().remaining_ms(0, now + 2300), 28'992);
    const Json log = Json::parse(match.archive_log(now + 2300));
    EXPECT_EQ(log.at("record").at("pending_elapsed_ms").as_uint("pending"), 1000U);
    auto restored = Match::restore(catalog(), host(), log);
    restored->resume(30'000);
    EXPECT_EQ(restored->clock().remaining_ms(0, 30'000), 28'992);
    play_agent_first(*restored, 34'000);
    EXPECT_EQ(restored->clock().remaining_ms(0, 34'000), 24'992);
    EXPECT_EQ(restored->clock().remaining_ms(1, 34'000), 34'996);
}

// Other seats see only a concealed report's presence until finish.
TEST(MatchHost, ConcealedAgentReportsAreWithheldFromOtherSeats) {
    Match match(catalog(), host(), settings({agent("A"), human()}), 1'700'000'000'000ULL);
    match.start(0);
    double now = 1;
    for (int turn = 0; turn < 40 && match.status() == MatchStatus::Running; ++turn) {
        if (const std::optional<Job> job = match.job()) {
            if (job->concealed) {
                match.publish(job->id, R"({"secret":true})", 1);
                const Json hidden = state(match, 1, now).at("thinking").at("live");
                EXPECT_TRUE(hidden.at("concealed").as_bool("concealed"));
                EXPECT_FALSE(hidden.find("secret"));
                EXPECT_TRUE(state(match, 0, now).at("thinking").at("live").find("secret"));
                match.play_agent(job->id, 0, R"({"secret":true})", now);
                const auto search = [](const Json& log) {
                    const Json::Array& reports = log.at("reports").as_array("reports");
                    const auto move = std::find_if(reports.rbegin(), reports.rend(),
                        [](const Json& report) { return !report.at("search").is_null(); });
                    return move->at("search");
                };
                EXPECT_FALSE(search(Json::parse(match.export_log(1, now))).find("secret"));
                EXPECT_TRUE(search(Json::parse(match.export_log(0, now))).find("secret"));
                EXPECT_TRUE(search(Json::parse(match.archive_log(now))).find("secret"));
                return;
            }
            const auto& choices = match.episode().legal_choices();
            const auto blind = std::find_if(choices.begin(), choices.end(), is_blind_reservation);
            const std::size_t index = blind == choices.end() ? 0 : static_cast<std::size_t>(blind - choices.begin());
            match.play_agent(job->id, index, "{}", now++);
        } else {
            const Json view = state(match, 1, now);
            match.play(view.at("choices").as_array("choices")[0].at("key").as_string("key"),
                       view.at("revision").as_uint("revision"), now++);
        }
    }
    FAIL() << "the agent never searched holding a concealed card";
}

TEST(MatchHost, ArchiveCountsOrdinaryAgentResultsAgainstHumans) {
    Match match(catalog(), host(), settings({human(), agent("A")}, kOneSecond, false),
                1'700'000'000'000ULL);
    match.start(0);
    static_cast<void>(match.state(0, std::nullopt, 5000));
    const Json summary = log_summary(Json::parse(match.archive_log(5000)), "test-match-log");
    EXPECT_FALSE(summary.at("ordinary").as_bool("ordinary"));
    EXPECT_THROW(log_summary(Json::parse(match.archive_log(5000)), "other"), std::invalid_argument);
    Json overplaced = Json::parse(match.archive_log(5000));
    Json record = overplaced.at("record");
    Json result = record.at("result");
    result.set("placements", Json::parse("[1,1,1,1,1]"));
    record.set("result", result);
    overplaced.set("record", record);
    EXPECT_THROW(log_summary(overplaced, "test-match-log"), std::invalid_argument);
    Json ordinary = summary;
    ordinary.set("ordinary", Json(true));
    const Json records = archive_records({summary, ordinary});
    ASSERT_EQ(records.as_array("records").size(), 1U);
    EXPECT_EQ(records.as_array("records")[0].at("agent_wins").as_uint("wins"), 1U);
    EXPECT_EQ(records.as_array("records")[0].at("other_finished").as_uint("other"), 1U);
    // An actor seated twice plays one game against the human, whichever of its seats wins.
    Match table(catalog(), host(), settings({human(), agent("A"), agent("A")}, kOneSecond, false),
                1'700'000'000'000ULL);
    table.start(0);
    static_cast<void>(table.state(0, std::nullopt, 5000));
    Json shared = log_summary(Json::parse(table.archive_log(5000)), "test-match-log");
    EXPECT_EQ(shared.at("result").at("placements"), Json::parse("[3,1,1]"));
    shared.set("ordinary", Json(true));
    const Json table_records = archive_records({shared});
    ASSERT_EQ(table_records.as_array("records").size(), 1U);
    EXPECT_EQ(table_records.as_array("records")[0].at("agent_wins").as_uint("wins"), 1U);
    EXPECT_EQ(table_records.as_array("records")[0].at("draws").as_uint("draws"), 0U);
}

// Two humans have no agent of their own; the analyst still grades each decision from its actor's seat.
TEST(MatchHost, AnUnseatedAnalystGradesPastDecisionsAcrossPauses) {
    Match match(catalog(), host(), settings({human(), human()}, kPractice, false), 1'700'000'000'000ULL);
    match.start(0);
    double now = 1;
    std::vector<std::string> keys;
    const auto play_first = [&](const bool blind) {
        const auto& choices = match.episode().legal_choices();
        const auto chosen = blind ? std::find_if(choices.begin(), choices.end(), is_blind_reservation)
                                  : choices.begin();
        ASSERT_NE(chosen, choices.end());
        keys.push_back(choice_key(*chosen));
        match.play(keys.back(), match.episode().decided(), now++);
    };
    play_first(true);
    play_first(false);
    play_first(false);
    EXPECT_THROW(match.grade("A"), std::invalid_argument);  // Still running.
    match.pause(now);
    EXPECT_THROW(match.grade("unoffered"), std::invalid_argument);
    match.grade("A");
    const auto grade_one = [&] {
        const Job job = *match.job();
        EXPECT_EQ(job.kind, JobKind::Grade);
        EXPECT_EQ(job.played, keys[*job.position]);
        EXPECT_EQ(match.job_episode()->decided(), *job.position);
        EXPECT_EQ(match.job_episode()->current_player(), job.seat);
        match.publish(job.id, R"({"secret":true})", 1);
        match.finish(job.id, now);
    };
    grade_one();
    match.resume(now);
    EXPECT_FALSE(match.job());
    play_first(false);
    match.pause(now);
    match.grade("A");
    EXPECT_EQ(*match.job()->position, 1U);
    while (match.job()) grade_one();

    // Seat 0 decided its second turn holding a face-down card, so seat 1 learns only that.
    const Json own = Json::parse(match.grades(0, 0));
    const Json other = Json::parse(match.grades(1, 0));
    ASSERT_EQ(own.at("grades").as_array("grades").size(), 4U);
    EXPECT_TRUE(own.at("grades").as_array("grades")[2].find("secret"));
    EXPECT_FALSE(other.at("grades").as_array("grades")[2].find("secret"));
    EXPECT_TRUE(other.at("grades").as_array("grades")[1].find("secret"));
    // The player saw analysis before the finish.
    EXPECT_TRUE(Json::parse(match.archive_log(now)).at("show_analysis").as_bool("show_analysis"));
}

}  // namespace
