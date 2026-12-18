#include "splendor/record.hpp"

#include <charconv>
#include <stdexcept>
#include <string>

namespace splendor {
namespace {

[[noreturn]] void reject(const std::string& message) { throw std::invalid_argument(message); }

std::uint64_t seed(const Json& value, const char* what) {
    const std::string& text = value.as_string(what);
    std::uint64_t out{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), out);
    if (text.empty() || error != std::errc{} || end != text.data() + text.size()
        || (text.size() > 1 && text.front() == '0')) {
        reject(std::string(what) + " must be a canonical uint64 decimal string");
    }
    return out;
}

void require_contract(const Json& record, const std::string_view key, const std::string_view expected) {
    if (record.at(key).as_string(key) != expected) {
        reject(std::string(key) + " is not this engine's " + std::string(expected));
    }
}

}  // namespace

Json game_record(const TurnEpisode& episode, const bool timed_out) {
    if (timed_out && episode.is_terminal()) reject("a finished game cannot time out");
    Json::Array decisions;
    decisions.reserve(episode.decided());
    for (std::size_t index = 0; index < episode.decided(); ++index) {
        decisions.emplace_back(choice_key(episode.decided_choice(index)));
    }
    Json result;
    if (episode.terminal()) {
        result = match_result_json(match_result(*episode.terminal()));
    } else if (timed_out) {
        result = match_result_json(timeout_result(episode.world().state, episode.current_player()));
    }
    const Catalog& catalog = episode.catalog();
    return Json(Json::Object{
        {"record_contract", Json(kGameRecordContract)},
        {"game_contract", Json(game_contract(episode.player_count()))},
        {"staged_action_contract", Json(kStagedActionContract)},
        {"seed_contract", Json(kSeedContract)},
        {"catalog", Json(Json::Object{
            {"contract", Json(catalog.contract())}, {"payload_sha256", Json(catalog.payload_sha256())}})},
        {"player_count", Json(episode.player_count())},
        {"max_game_plies", Json(episode.max_game_plies())},
        {"setup_seed", Json(std::to_string(episode.setup_seed()))},
        {"episode_seed", Json(std::to_string(episode.episode_seed()))},
        {"decisions", Json(std::move(decisions))},
        {"result", std::move(result)},
    });
}

ReplayedRecord replay_record(const Json& record, const Catalog& catalog) {
    record.closed({"record_contract", "game_contract", "staged_action_contract", "seed_contract", "catalog",
                   "player_count", "max_game_plies", "setup_seed", "episode_seed", "decisions", "result"},
                  "game record");
    require_contract(record, "record_contract", kGameRecordContract);
    const auto players = static_cast<std::uint8_t>(record.at("player_count").as_uint("player_count", 8));
    if (!supported_player_count(players)) reject("player count is unsupported");
    require_contract(record, "game_contract", game_contract(players));
    require_contract(record, "staged_action_contract", kStagedActionContract);
    require_contract(record, "seed_contract", kSeedContract);
    const Json& pinned = record.at("catalog");
    pinned.closed({"contract", "payload_sha256"}, "catalog");
    if (pinned.at("contract").as_string("catalog contract") != catalog.contract()
        || pinned.at("payload_sha256").as_string("catalog payload_sha256") != catalog.payload_sha256()) {
        reject("the record was played with another catalog");
    }
    ReplayedRecord replayed{std::make_unique<TurnEpisode>(
        catalog, players,
        static_cast<std::uint32_t>(record.at("max_game_plies").as_uint("max_game_plies", 32, true)),
        seed(record.at("setup_seed"), "setup_seed"), seed(record.at("episode_seed"), "episode_seed")), {}};
    TurnEpisode& episode = *replayed.episode;
    const Json::Array& decisions = record.at("decisions").as_array("decisions");
    for (std::size_t index = 0; index < decisions.size(); ++index) {
        const std::string& key = decisions[index].as_string("decision key");
        if (episode.is_terminal()) reject("decision " + std::to_string(index) + " follows the end of the game");
        try {
            episode.select(std::string_view(key));
        } catch (const std::invalid_argument&) {
            reject("decision " + std::to_string(index) + " is not legal at its position");
        }
    }
    const Json& logged = record.at("result");
    if (episode.terminal()) {
        replayed.result = match_result(*episode.terminal());
    } else if (!logged.is_null()) {
        replayed.result = timeout_result(episode.world().state, episode.current_player());
    }
    if (!(logged == (replayed.result ? match_result_json(*replayed.result) : Json()))) {
        reject("the record's result is not its replayed game's");
    }
    return replayed;
}

}  // namespace splendor
