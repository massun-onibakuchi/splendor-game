#include "splendor/episode.hpp"
#include "splendor/match.hpp"
#include "splendor/seed.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>

namespace {

using namespace splendor;
using Places = std::array<std::uint8_t, kMaxPlayers>;

// Seats never eliminated rank first, later eliminations ahead of earlier ones; a target finish ranks
// the seats still playing by prestige, then fewer purchases. Equal seats share a place.
TEST(MatchTest, PlacementsRankEliminationsThenTheOfficialTieBreak) {
    // Seat 2 left after seat 0 and outranks it; both trail every seat still playing.
    const MatchResult dropped{MatchTermination::TargetScoreEqualTurns, 4, {15, 15, 20, 9}, {10, 12, 3, 4}, {1, 0, 2, 0}};
    EXPECT_EQ(match_placements(dropped), (Places{4, 1, 3, 2}));
    const MatchResult tied{MatchTermination::TargetScoreEqualTurns, 4, {15, 15, 12, 15}, {10, 12, 5, 10}, {}};
    EXPECT_EQ(match_placements(tied), (Places{1, 3, 4, 1}));

    const Json json = match_result_json(dropped);
    EXPECT_EQ(json.at("eliminated"), Json::parse("[0,2]"));
    EXPECT_EQ(json.at("placements"), Json::parse("[4,1,3,2]"));
}

// The ply cap and an arena's end leave the game unfinished: every seat still playing draws, whatever
// its prestige, and eliminations still rank below them.
TEST(MatchTest, UnfinishedGamesTieTheSeatsStillPlaying) {
    const MatchResult capped{MatchTermination::MaxGamePlies, 3, {9, 4, 9}, {3, 1, 2}, {}};
    EXPECT_EQ(match_placements(capped), (Places{1, 1, 1, 0}));
    const MatchResult capped_after_timeout{MatchTermination::MaxGamePlies, 3, {9, 4, 9}, {3, 1, 2}, {0, 1, 0}};
    EXPECT_EQ(match_placements(capped_after_timeout), (Places{1, 3, 1, 0}));
    const MatchResult ended{MatchTermination::Ended, 4, {11, 4, 7, 2}, {6, 2, 5, 1}, {0, 2, 0, 1}};
    EXPECT_EQ(match_placements(ended), (Places{1, 3, 1, 4}));
    const MatchResult duel{MatchTermination::Ended, 2, {11, 4}, {6, 2}, {1, 0}};
    EXPECT_EQ(match_placements(duel), (Places{2, 1, 0, 0}));
}

// Without eliminations, first place is exactly the outcome law's winners after a target finish, and
// every seat at the cap, where the law names no winner.
TEST(MatchTest, FirstPlaceFollowsTheOutcomeLaw) {
    const Catalog catalog = Catalog::load(SPLENDOR_GAME_CATALOG);
    std::array<std::size_t, 2> ends{};
    for (const std::uint8_t players : {2, 3, 4}) {
        for (std::uint64_t game = 0; game < 10; ++game) {
            TurnEpisode episode(catalog, players, game % 2 == 0 ? 400 : 12, game, game + 1);
            while (!episode.is_terminal()) {
                episode.select(derive64(episode.decision_seed(), "pick") % episode.legal_choices().size());
            }
            const TerminalFacts& terminal = *episode.terminal();
            const bool capped = terminal.reason == TerminalReason::MaxGamePlies;
            ++ends[capped];
            const auto places = match_placements(
                match_result(episode.world().state, match_termination(terminal.reason), {}));
            for (std::uint8_t seat = 0; seat < players; ++seat) {
                EXPECT_EQ(places[seat] == 1, capped || contains(terminal.winners, seat));
            }
        }
    }
    EXPECT_GT(ends[0], 0U);
    EXPECT_GT(ends[1], 0U);
}

TEST(MatchTest, DecidedHistoryKeepsSelectedDecisionsAsEachSeatKnewThem) {
    const Catalog catalog = Catalog::load(SPLENDOR_GAME_CATALOG);
    TurnEpisode episode(catalog, 2, 40, 7, 8);
    std::vector<Decision> worlds;
    std::vector<TurnChoice> chosen;
    while (!episode.is_terminal()) {
        const auto& choices = episode.legal_choices();
        const auto blind = std::find_if(choices.begin(), choices.end(), [](const TurnChoice& choice) {
            return choice.is_main() && choice.family() == PrimaryFamily::ReserveBlind;
        });
        worlds.push_back(episode.world());
        chosen.push_back(blind == choices.end() ? choices.back() : *blind);
        episode.select(choice_key(chosen.back()));
    }
    ASSERT_EQ(episode.decided(), worlds.size());
    bool concealed = false;
    for (std::size_t index = 0; index < worlds.size(); ++index) {
        EXPECT_EQ(episode.decided_choice(index), chosen[index]);
        for (std::uint8_t observer = 0; observer < 2; ++observer) {
            const PlayerView view = episode.decided_view(index, observer);
            EXPECT_EQ(view, observe(worlds[index], observer));
            for (const auto& reserve : view.state().players[1 - observer].reserves) {
                if (reserve && reserve->concealed) {
                    concealed = true;
                    EXPECT_FALSE(reserve->card_id);
                }
            }
        }
    }
    EXPECT_TRUE(concealed);
    EXPECT_THROW(episode.decided_view(worlds.size(), 0), std::out_of_range);
}

}  // namespace
