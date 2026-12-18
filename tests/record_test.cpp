#include "splendor/record.hpp"
#include "splendor/seed.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace {

using namespace splendor;

Json& member(Json& object, const std::string_view key) {
    for (auto& [name, value] : object.as_object("object")) {
        if (name == key) return value;
    }
    throw std::logic_error("missing member");
}

void play(TurnEpisode& episode, const std::size_t decisions) {
    for (std::size_t made = 0; made < decisions && !episode.is_terminal(); ++made) {
        episode.select(derive64(episode.decision_seed(), "pick") % episode.legal_choices().size());
    }
}

void expect_same_game(const TurnEpisode& replayed, const TurnEpisode& played) {
    ASSERT_EQ(replayed.decided(), played.decided());
    for (std::size_t index = 0; index < played.decided(); ++index) {
        EXPECT_EQ(replayed.decided_choice(index), played.decided_choice(index));
    }
    EXPECT_EQ(replayed.world(), played.world());
    EXPECT_EQ(replayed.terminal(), played.terminal());
    EXPECT_EQ(replayed.legal_choices(), played.legal_choices());
}

// A record is the game: its text replays to the same decisions, positions and result,
// finished, pending, or lost on time at the pending decision.
TEST(Record, ReplaysEveryGameItRecords) {
    const Catalog catalog = Catalog::load(SPLENDOR_GAME_CATALOG);
    for (const std::uint8_t players : {2, 3, 4}) {
        for (std::uint64_t game = 0; game < 3; ++game) {
            TurnEpisode episode(catalog, players, 400, derive64(game, "setup"), derive64(game, "episode"));
            play(episode, 25);
            ASSERT_FALSE(episode.is_terminal());
            const ReplayedRecord pending = replay_record(Json::parse(game_record(episode).dump()), catalog);
            expect_same_game(*pending.episode, episode);
            EXPECT_FALSE(pending.result);
            const ReplayedRecord timeout = replay_record(game_record(episode, true), catalog);
            expect_same_game(*timeout.episode, episode);
            EXPECT_EQ(timeout.result, timeout_result(episode.world().state, episode.current_player()));

            play(episode, 10'000);
            ASSERT_TRUE(episode.is_terminal());
            const ReplayedRecord finished = replay_record(Json::parse(game_record(episode).dump()), catalog);
            expect_same_game(*finished.episode, episode);
            EXPECT_EQ(finished.result, match_result(*episode.terminal()));
            EXPECT_THROW(game_record(episode, true), std::invalid_argument);
        }
    }
}

TEST(Record, RejectsWhatItsGameDidNotPlay) {
    const Catalog catalog = Catalog::load(SPLENDOR_GAME_CATALOG);
    TurnEpisode episode(catalog, 2, 400, 3, 4);
    play(episode, 10'000);
    const Json record = game_record(episode);
    const auto rejected = [&](const auto& edit) {
        Json tampered = record;
        edit(tampered);
        EXPECT_THROW(replay_record(tampered, catalog), std::invalid_argument);
    };
    rejected([](Json& r) { member(r, "catalog").set("payload_sha256", Json(std::string(64, '0'))); });
    rejected([](Json& r) { r.set("seed_contract", Json("another-seed-namespace")); });
    rejected([](Json& r) { r.set("game_contract", Json(game_contract(3))); });
    rejected([](Json& r) { r.set("setup_seed", Json("03")); });
    rejected([](Json& r) { r.set("annotations", Json::array()); });
    rejected([](Json& r) { member(r, "decisions").as_array("decisions")[3] = Json("main|pass_forced"); });
    rejected([](Json& r) { member(r, "decisions").push(member(r, "decisions").as_array("decisions").back()); });
    rejected([](Json& r) { member(r, "decisions").as_array("decisions").pop_back(); });
    rejected([](Json& r) { r.set("result", Json()); });
    rejected([](Json& r) { member(r, "result").set("winners", Json::array()); });
}

}  // namespace
