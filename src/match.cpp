#include "splendor/match.hpp"

#include <stdexcept>

namespace splendor {

std::string_view match_termination_name(const MatchTermination reason) {
    switch (reason) {
        case MatchTermination::TargetScoreEqualTurns: return "target_score_equal_turns";
        case MatchTermination::MaxGamePlies: return "max_game_plies";
        case MatchTermination::Timeout: return "timeout";
    }
    throw std::invalid_argument("unknown match termination");
}

MatchResult match_result(const TerminalFacts& terminal) {
    return {
        terminal.reason == TerminalReason::TargetScoreEqualTurns
            ? MatchTermination::TargetScoreEqualTurns : MatchTermination::MaxGamePlies,
        terminal.player_count, terminal.winners, terminal.final_prestige,
        terminal.purchased_cards, std::nullopt};
}

Json match_result_json(const MatchResult& result) {
    Json::Array winners, prestige, purchased;
    for (std::uint8_t seat = 0; seat < result.player_count; ++seat) {
        if (contains(result.winners, seat)) winners.emplace_back(seat);
        prestige.emplace_back(result.final_prestige[seat]);
        purchased.emplace_back(result.purchased_cards[seat]);
    }
    return Json(Json::Object{
        {"reason", Json(match_termination_name(result.reason))},
        {"winners", Json(std::move(winners))},
        {"final_prestige", Json(std::move(prestige))},
        {"purchased_cards", Json(std::move(purchased))},
        {"timed_out_seat", result.timed_out_seat ? Json(*result.timed_out_seat) : Json()},
    });
}

MatchResult timeout_result(const State& state, const std::uint8_t loser) {
    if (loser >= state.player_count) throw std::invalid_argument("timeout seat is out of range");
    const auto seated = static_cast<SeatMask>((1U << state.player_count) - 1);
    MatchResult result{
        MatchTermination::Timeout, state.player_count,
        static_cast<SeatMask>(seated & ~(1U << loser)), {}, {}, loser};
    for (std::size_t seat = 0; seat < state.player_count; ++seat) {
        result.final_prestige[seat] = state.players[seat].prestige;
        result.purchased_cards[seat] = state.players[seat].purchased_cards;
    }
    return result;
}

std::optional<MatchResult> adjudicate_timeout(
    const GameClock& clock, const State& state, const double now_ms) {
    const auto actor = clock.actor();
    if (!actor || !clock.loses_on_time(*actor) || !clock.expired(now_ms)) return std::nullopt;
    if (*actor != state.current_player) {
        throw std::logic_error("match clock does not belong to the pending actor");
    }
    return timeout_result(state, *actor);
}

std::array<std::uint8_t, kMaxPlayers> match_placements(const MatchResult& result) {
    if (!supported_player_count(result.player_count)) throw std::invalid_argument("player count is unsupported");
    const auto ahead = [&](const std::size_t seat, const std::size_t other) {
        switch (result.reason) {
            case MatchTermination::TargetScoreEqualTurns:
                return result.final_prestige[seat] > result.final_prestige[other]
                    || (result.final_prestige[seat] == result.final_prestige[other]
                        && result.purchased_cards[seat] < result.purchased_cards[other]);
            case MatchTermination::MaxGamePlies: return false;
            case MatchTermination::Timeout: return result.timed_out_seat == other && seat != other;
        }
        throw std::invalid_argument("unknown match termination");
    };
    std::array<std::uint8_t, kMaxPlayers> places{};
    for (std::size_t seat = 0; seat < result.player_count; ++seat) {
        places[seat] = 1;
        for (std::size_t other = 0; other < result.player_count; ++other) places[seat] += ahead(other, seat);
    }
    return places;
}

}  // namespace splendor
