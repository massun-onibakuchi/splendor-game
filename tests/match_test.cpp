#include "splendor/episode.hpp"
#include "splendor/match.hpp"
#include "splendor/replay.hpp"
#include "splendor/seed.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>

namespace {

TEST(MatchTest, TimeoutUsesSeatPolicyAndPreservesThePendingBoard) {
    using namespace splendor;
    const Catalog catalog = Catalog::load(
        SPLENDOR_GAME_CATALOG);
    State state = initial_state(catalog, 2, 120, 7);
    state.current_player = 1;
    state.game_ply = 1;
    state.players[0].prestige = 3;
    state.players[1].prestige = 8;
    state.players[1].purchased_cards = 4;
    const State before = state;

    GameClock bank({ClockKind::Bank, {100, 100}, {false, false}});
    EXPECT_FALSE(adjudicate_timeout(bank, state, 0));
    bank.run(1, 1, 10);
    EXPECT_FALSE(adjudicate_timeout(bank, state, 109));
    const auto result = adjudicate_timeout(bank, state, 110);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->reason, MatchTermination::Timeout);
    EXPECT_EQ(result->timed_out_seat, 1);
    EXPECT_EQ(result->winners, 0b01);  // Timeout beats prestige.
    EXPECT_EQ(result->final_prestige, (std::array<std::uint16_t, kMaxPlayers>{3, 8}));
    EXPECT_EQ(result->purchased_cards, (std::array<std::uint8_t, kMaxPlayers>{0, 4}));
    EXPECT_EQ(state, before);

    GameClock flagged({ClockKind::Turn, {100, 100}, {true, false}});
    flagged.run(1, 1, 0);
    EXPECT_FALSE(adjudicate_timeout(flagged, state, 1000));
    GameClock forfeit({ClockKind::Turn, {100, 100}, {false, true}});
    forfeit.run(1, 1, 0);
    forfeit.stop(40);
    EXPECT_FALSE(adjudicate_timeout(forfeit, state, 1000));
    forfeit.run(1, 1, 1000);
    EXPECT_FALSE(adjudicate_timeout(forfeit, state, 1059));
    EXPECT_EQ(adjudicate_timeout(forfeit, state, 1060), result);

    GameClock restored({ClockKind::Turn, {100, 100}, {false, true}});
    restored.record(1, 1, 100);
    EXPECT_EQ(adjudicate_timeout(restored, state, 5000), result);
}

TEST(MatchTest, MultiplayerTimeoutLosesForTheTimedOutSeatAlone) {
    using namespace splendor;
    const Catalog catalog = Catalog::load(SPLENDOR_GAME_CATALOG);
    State state = initial_state(catalog, 3, 120, 7);
    state.current_player = 1;
    state.game_ply = 1;
    GameClock bank({ClockKind::Bank, {100, 100, 100}, {}});
    bank.run(1, 1, 0);
    const auto result = adjudicate_timeout(bank, state, 100);
    ASSERT_TRUE(result);
    EXPECT_EQ(result->player_count, 3);
    EXPECT_EQ(result->winners, 0b101);
    EXPECT_EQ(match_utilities(*result), (std::array<double, kMaxPlayers>{0.25, -0.5, 0.25, 0.0}));
    EXPECT_EQ(match_placements(*result), (std::array<std::uint8_t, kMaxPlayers>{1, 3, 1, 0}));
}

// Places refine the winners for ratings: the outcome law orders every seat, equals share a
// place, and the winners are exactly the first place.
TEST(MatchTest, PlacementsRankEverySeatUnderTheOutcomeLaw) {
    using namespace splendor;
    const MatchResult finished{
        MatchTermination::TargetScoreEqualTurns, 4, 0b1001, {15, 15, 12, 15}, {10, 12, 5, 10}, std::nullopt};
    EXPECT_EQ(match_placements(finished), (std::array<std::uint8_t, kMaxPlayers>{1, 3, 4, 1}));
    const MatchResult capped{MatchTermination::MaxGamePlies, 3, 0, {9, 4, 7}, {3, 1, 2}, std::nullopt};
    EXPECT_EQ(match_placements(capped), (std::array<std::uint8_t, kMaxPlayers>{1, 1, 1, 0}));

    const Catalog catalog = Catalog::load(SPLENDOR_GAME_CATALOG);
    for (const std::uint8_t players : {2, 3, 4}) {
        for (std::uint64_t game = 0; game < 10; ++game) {
            TurnEpisode episode(catalog, players, 400, game, game + 1);
            while (!episode.is_terminal()) {
                episode.select(derive64(episode.decision_seed(), "pick") % episode.legal_choices().size());
            }
            const MatchResult result = match_result(*episode.terminal());
            const auto places = match_placements(result);
            for (std::uint8_t seat = 0; seat < players; ++seat) {
                EXPECT_EQ(places[seat] == 1, contains(result.winners, seat) || result.winners == 0);
            }
        }
    }
}

TEST(MatchTest, FinishedGameCannotBecomeATimeout) {
    using namespace splendor;
    const Catalog catalog = Catalog::load(
        SPLENDOR_GAME_CATALOG);
    TurnEpisode episode(catalog, 2, 1, 7, 8);
    GameClock clock({ClockKind::Bank, {100, 100}, {}});
    clock.run(episode.current_player(), episode.game_ply(), 0);
    while (!episode.is_terminal()) episode.select(std::size_t{0});
    EXPECT_FALSE(episode.adjudicate_timeout(clock, 1000));
    EXPECT_EQ(episode.terminal()->reason, TerminalReason::MaxGamePlies);
}

TEST(MatchTest, DecidedHistoryKeepsSelectedDecisionsAsEachSeatKnewThem) {
    using namespace splendor;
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

TEST(MatchTest, ReplayRequiresAllGeneratedFactsButNotRenderedChoices) {
    using namespace splendor;
    const Catalog catalog = Catalog::load(
        SPLENDOR_GAME_CATALOG);
    TurnEpisode source(catalog, 2, 12, 7, 8);
    std::vector<TurnTraceStep> generated = source.drain_trace();
    std::vector<std::string> keys;
    while (!source.is_terminal()) {
        keys.push_back(choice_key(source.legal_choices().back()));
        source.select(keys.back());
        auto steps = source.drain_trace();
        generated.insert(generated.end(), steps.begin(), steps.end());
    }
    std::vector<RecordedStep> expected;
    for (const TurnTraceStep& step : generated) {
        expected.push_back({step.game_ply, step.actor, step.forced, choice_key(step.choice),
                            step.refill_slot, step.refill_card});
    }
    TraceReplay verifier(expected);
    TurnEpisode replay(catalog, 2, 12, 7, 8);
    verifier.verify(replay.drain_trace());
    EXPECT_THROW(verifier.finish(), std::invalid_argument);
    for (const auto& key : keys) {
        replay.select(key);
        verifier.verify(replay.drain_trace());
    }
    verifier.finish();
    EXPECT_EQ(replay.world(), source.world());
    ASSERT_FALSE(expected.empty());
    auto altered = expected;
    altered.front().action_key += "|";
    TraceReplay mismatch(std::move(altered));
    EXPECT_THROW(mismatch.verify(generated), std::invalid_argument);
    EXPECT_THROW(verifier.verify(generated), std::invalid_argument);
}

}  // namespace
