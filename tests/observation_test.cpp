#include "splendor/episode.hpp"
#include "splendor/observation.hpp"
#include "splendor/seed.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

using namespace splendor;

constexpr std::uint32_t kCap = 400;

Catalog load_catalog() { return Catalog::load(SPLENDOR_GAME_CATALOG); }

std::array<std::uint8_t, kObservationBytes> encoded(const Observation& observation) {
    std::array<std::uint8_t, kObservationBytes> bytes{};
    encode_observation(observation, bytes);
    return bytes;
}

// Bytes and JSON text decode to the observation they encode, and decoding is canonical.
void expect_round_trip(const Observation& observation, const Catalog& catalog) {
    ASSERT_TRUE(validate_observation(observation, catalog)) << validate_observation(observation, catalog).message;
    const auto bytes = encoded(observation);
    const Observation decoded = decode_observation(bytes, catalog);
    EXPECT_EQ(decoded, observation);
    EXPECT_EQ(encoded(decoded), bytes);
    EXPECT_EQ(parse_observation(Json::parse(observation_json(observation).dump()), catalog), observation);
}

std::size_t concealed_reserves(const State& state) {
    std::size_t count = 0;
    for (const PlayerState& player : seated(state)) {
        for (const auto& reserve : player.reserves) count += reserve && reserve->concealed;
    }
    return count;
}

// A referee's episode and a participant decoding what it is sent agree: every seat's and the
// public's observation crosses the boundary unchanged, the actor's decodes to the episode's
// own legal choices, and history reproduces what each seat was sent.
TEST(Observation, EveryDecisionCrossesTheBoundaryAsTheEpisodeHoldsIt) {
    const Catalog catalog = load_catalog();
    std::size_t hidden = 0;
    for (const std::uint8_t players : {2, 3, 4}) {
        for (std::uint64_t game = 0; game < 4; ++game) {
            TurnEpisode episode(catalog, players, kCap, derive64(game, "setup"), derive64(game, "episode"));
            std::vector<std::vector<Observation>> sent;
            while (!episode.is_terminal()) {
                const Decision& world = episode.world();
                std::vector<Observation>& seen = sent.emplace_back();
                for (std::uint8_t seat = 0; seat < players; ++seat) {
                    const Observation observation = seat_observation(world, seat, kCap);
                    EXPECT_EQ(observation.decision, episode.view(seat).decision());
                    expect_round_trip(observation, catalog);
                    if (seat == episode.current_player()) {
                        const Observation decoded = decode_observation(encoded(observation), catalog);
                        EXPECT_EQ(decision_choices(decoded.decision, kCap, catalog), episode.legal_choices());
                    }
                    // Any knowledge of the world projects to the same public observation.
                    EXPECT_EQ(public_observation(observation.decision, kCap), public_observation(world, kCap));
                    seen.push_back(observation);
                }
                const Observation spectator = public_observation(world, kCap);
                expect_round_trip(spectator, catalog);
                seen.push_back(spectator);
                hidden += concealed_reserves(world.state);

                const auto& choices = episode.legal_choices();
                const auto blind = std::find_if(choices.begin(), choices.end(), [](const TurnChoice& choice) {
                    return choice.is_main() && choice.family() == PrimaryFamily::ReserveBlind;
                });
                const std::uint64_t pick = derive64(episode.decision_seed(), "pick");
                episode.select(blind != choices.end() && pick % 4 == 0
                    ? static_cast<std::size_t>(blind - choices.begin())
                    : static_cast<std::size_t>(pick % choices.size()));
            }
            ASSERT_EQ(episode.decided(), sent.size());
            for (std::size_t index = 0; index < sent.size(); ++index) {
                const Decision world = episode.decided_world(index);
                for (std::uint8_t seat = 0; seat < players; ++seat) {
                    EXPECT_EQ(seat_observation(world, seat, kCap), sent[index][seat]);
                }
                EXPECT_EQ(public_observation(world, kCap), sent[index].back());
            }
        }
    }
    EXPECT_GT(hidden, 0U) << "games must exercise concealed reserves";
}

// A finished game's final position crosses the boundary like any decision.
TEST(Observation, FinalPositionsCrossTheBoundary) {
    const Catalog catalog = load_catalog();
    for (const std::uint8_t players : {2, 3, 4}) {
        TurnEpisode episode(catalog, players, kCap, derive64(players, "setup"), derive64(players, "episode"));
        while (!episode.is_terminal()) {
            episode.select(derive64(episode.decision_seed(), "pick") % episode.legal_choices().size());
        }
        for (std::uint8_t seat = 0; seat < players; ++seat) {
            expect_round_trip(seat_observation(episode.world(), seat, kCap), catalog);
        }
        expect_round_trip(public_observation(episode.world(), kCap), catalog);
    }
}

// A world in which seat 1 conceals a card from seat 0 and from the public.
Decision concealing_world(const Catalog& catalog) {
    State state = initial_state(catalog, 2, kCap, 5);
    const std::uint16_t card = state.unknown_card_ids.front();
    state.players[1].reserves[0] = Reserve{catalog.card(card).tier, card, true};
    state.unknown_card_ids.erase(card);
    return Decision{state, DecisionPhase::Main};
}

TEST(Observation, PublicKnowledgeHidesEveryConcealedIdentity) {
    const Catalog catalog = load_catalog();
    const Decision world = concealing_world(catalog);
    const State& state = world.state;
    const std::uint16_t card = *state.players[1].reserves[0]->card_id;
    const State spectator = observe_public(state);
    EXPECT_TRUE(observed_publicly(spectator));
    EXPECT_FALSE(observed_publicly(state));
    EXPECT_FALSE(spectator.players[1].reserves[0]->card_id);
    EXPECT_TRUE(spectator.unknown_card_ids.contains(card));
    EXPECT_EQ(observe_public(spectator), spectator);
    EXPECT_EQ(observe_public(observe(state, 0)), spectator);
    EXPECT_EQ(observe_public(observe(state, 1)), spectator);
    EXPECT_TRUE(validate_state(spectator, kCap, catalog));
}

std::size_t offset(const std::string_view name) {
    const auto field = std::find_if(kObservationFields.begin(), kObservationFields.end(),
        [&](const ObservationField& candidate) { return candidate.name == name; });
    if (field == kObservationFields.end()) throw std::logic_error("unknown observation field");
    return field->offset;
}

Json& member(Json& object, const std::string_view key) {
    for (auto& [name, value] : object.as_object("object")) {
        if (name == key) return value;
    }
    throw std::logic_error("missing member");
}

TEST(Observation, DecodingRejectsWhatNoObserverCouldHold) {
    const Catalog catalog = load_catalog();
    const Decision world = concealing_world(catalog);
    const auto owner = encoded(seat_observation(world, 1, kCap));
    const auto other = encoded(seat_observation(world, 0, kCap));
    const auto rejected = [&](std::array<std::uint8_t, kObservationBytes> bytes, const auto& edit) {
        edit(bytes);
        EXPECT_THROW(decode_observation(bytes, catalog), std::invalid_argument);
    };
    // Knowledge: the owner's card under another seat or the public, or a seat missing its own.
    rejected(owner, [](auto& bytes) { bytes[offset("observer")] = 0; });
    rejected(owner, [](auto& bytes) { bytes[offset("observer")] = kObservationAbsent; });
    rejected(other, [](auto& bytes) { bytes[offset("observer")] = 1; });
    rejected(other, [](auto& bytes) { bytes[offset("observer")] = 2; });
    // Canonical form: version, unused bytes, phase, flags, empty slots and card range.
    rejected(other, [](auto& bytes) { bytes[offset("version")] = kObservationVersion + 1; });
    rejected(other, [](auto& bytes) { bytes[offset("endgame_trigger_player") + 1] = 1; });
    rejected(other, [](auto& bytes) { bytes[offset("phase")] = 2; });
    rejected(owner, [](auto& bytes) { bytes[offset("reserve_concealed") + kReserveSlotsPerPlayer] = 2; });
    rejected(other, [](auto& bytes) { bytes[offset("reserve_card_id") + 1] = 0; });
    rejected(other, [](auto& bytes) { bytes[offset("unknown_card_bits") + 11] |= 0x80; });
    // Games finish at MAIN: here the cap ends one at ply 2, which no CLEANUP follows.
    const auto capped = [](auto& bytes) {
        bytes[offset("max_game_plies")] = 2;
        bytes[offset("max_game_plies") + 1] = 0;
        bytes[offset("game_ply")] = 2;
    };
    auto finished = other;
    capped(finished);
    EXPECT_TRUE(splendor::terminal_facts(decode_observation(finished, catalog).decision.state, 2));
    rejected(other, [&](auto& bytes) {
        capped(bytes);
        bytes[offset("phase")] = static_cast<std::uint8_t>(DecisionPhase::Cleanup);
    });
    // No position lies past its cap.
    rejected(other, [&](auto& bytes) {
        capped(bytes);
        bytes[offset("max_game_plies")] = 1;
    });
    EXPECT_THROW(decode_observation(std::span(other).first(kObservationBytes - 1), catalog), std::invalid_argument);

    Json leaked = observation_json(seat_observation(world, 0, kCap));
    Json& seat = member(leaked, "players").as_array("players")[1];
    member(seat, "reserves").as_array("reserves")[0].set(
        "card_id", Json(*world.state.players[1].reserves[0]->card_id));
    EXPECT_THROW(parse_observation(leaked, catalog), std::invalid_argument);
    Json extra = observation_json(seat_observation(world, 0, kCap));
    extra.set("decision_seed", Json(1));
    EXPECT_THROW(parse_observation(extra, catalog), std::invalid_argument);
}

}  // namespace
