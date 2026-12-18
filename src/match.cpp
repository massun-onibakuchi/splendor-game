#include "splendor/match.hpp"

#include <stdexcept>

namespace splendor {

std::string_view match_termination_name(const MatchTermination reason) {
    switch (reason) {
        case MatchTermination::TargetScoreEqualTurns: return "target_score_equal_turns";
        case MatchTermination::MaxGamePlies: return "max_game_plies";
        case MatchTermination::Ended: return "ended";
    }
    throw std::invalid_argument("unknown match termination");
}

MatchTermination match_termination(const TerminalReason reason) noexcept {
    return reason == TerminalReason::TargetScoreEqualTurns
        ? MatchTermination::TargetScoreEqualTurns : MatchTermination::MaxGamePlies;
}

MatchResult match_result(
    const State& state,
    const MatchTermination reason,
    const std::array<std::uint8_t, kMaxPlayers>& eliminated) {
    MatchResult result{reason, state.player_count, {}, {}, eliminated};
    for (std::size_t seat = 0; seat < state.player_count; ++seat) {
        result.final_prestige[seat] = state.players[seat].prestige;
        result.purchased_cards[seat] = state.players[seat].purchased_cards;
    }
    return result;
}

std::array<std::uint8_t, kMaxPlayers> match_placements(const MatchResult& result) {
    if (!supported_player_count(result.player_count)) throw std::invalid_argument("player count is unsupported");
    // Larger stands higher: never eliminated above any elimination, later above earlier.
    const auto standing = [&](const std::size_t seat) {
        return result.eliminated[seat] == 0 ? kMaxPlayers + 1U : static_cast<unsigned>(result.eliminated[seat]);
    };
    const auto ahead = [&](const std::size_t seat, const std::size_t other) {
        if (standing(seat) != standing(other)) return standing(seat) > standing(other);
        // Seats still playing: only a target finish ranks them; the cap or an arena's end is a draw.
        if (result.reason != MatchTermination::TargetScoreEqualTurns) return false;
        if (result.final_prestige[seat] != result.final_prestige[other]) {
            return result.final_prestige[seat] > result.final_prestige[other];
        }
        return result.purchased_cards[seat] < result.purchased_cards[other];
    };
    std::array<std::uint8_t, kMaxPlayers> places{};
    for (std::size_t seat = 0; seat < result.player_count; ++seat) {
        places[seat] = 1;
        for (std::size_t other = 0; other < result.player_count; ++other) places[seat] += ahead(other, seat);
    }
    return places;
}

Json match_result_json(const MatchResult& result) {
    const auto places = match_placements(result);
    Json::Array prestige, purchased, eliminated, placements;
    for (std::uint8_t seat = 0; seat < result.player_count; ++seat) {
        prestige.emplace_back(result.final_prestige[seat]);
        purchased.emplace_back(result.purchased_cards[seat]);
        placements.emplace_back(places[seat]);
    }
    for (std::uint8_t order = 1; order <= result.player_count; ++order) {
        for (std::uint8_t seat = 0; seat < result.player_count; ++seat) {
            if (result.eliminated[seat] == order) eliminated.emplace_back(seat);
        }
    }
    return Json(Json::Object{
        {"reason", Json(match_termination_name(result.reason))},
        {"final_prestige", Json(std::move(prestige))},
        {"purchased_cards", Json(std::move(purchased))},
        {"eliminated", Json(std::move(eliminated))},
        {"placements", Json(std::move(placements))},
    });
}

}  // namespace splendor
