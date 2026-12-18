#include "splendor/observation.hpp"

#include "decision_validation.hpp"

#include <algorithm>
#include <stdexcept>
#include <string>

namespace splendor {
namespace {

constexpr std::size_t offset_of(const std::string_view name) {
    for (const ObservationField& field : kObservationFields) {
        if (field.name == name) return field.offset;
    }
    throw std::logic_error("unknown observation field");
}

constexpr std::size_t field_end(const ObservationField& field) {
    std::size_t elements = 1;
    for (std::size_t axis = 0; axis < field.rank; ++axis) elements *= field.shape[axis];
    return field.offset + field.width * elements;
}

// Fields ascend without overlap and the last one ends the encoding.
constexpr bool fields_tile_the_encoding() {
    std::size_t end = 0;
    for (const ObservationField& field : kObservationFields) {
        if (field.offset < end || field.offset % field.width != 0) return false;
        end = field_end(field);
    }
    return end == kObservationBytes;
}
static_assert(fields_tile_the_encoding());
static_assert(OptionalCardId::kEmptyRaw == kObservationAbsent && OptionalSeatId::kEmptyRaw == kObservationAbsent);
static_assert(kCardCount <= 8 * 12 && kMaxPlayers < kObservationAbsent);

constexpr std::size_t kVersionAt = offset_of("version");
constexpr std::size_t kPlayerCountAt = offset_of("player_count");
constexpr std::size_t kObserverAt = offset_of("observer");
constexpr std::size_t kPhaseAt = offset_of("phase");
constexpr std::size_t kMaxGamePliesAt = offset_of("max_game_plies");
constexpr std::size_t kGamePlyAt = offset_of("game_ply");
constexpr std::size_t kCurrentPlayerAt = offset_of("current_player");
constexpr std::size_t kStartingPlayerAt = offset_of("starting_player");
constexpr std::size_t kEndgameTriggerAt = offset_of("endgame_trigger_player");
constexpr std::size_t kBankAt = offset_of("bank_tokens");
constexpr std::size_t kNoblesAt = offset_of("noble_ids");
constexpr std::size_t kMarketAt = offset_of("market_card_ids");
constexpr std::size_t kUnknownAt = offset_of("unknown_card_bits");
constexpr std::size_t kTokensAt = offset_of("tokens");
constexpr std::size_t kBonusesAt = offset_of("bonuses");
constexpr std::size_t kPrestigeAt = offset_of("prestige");
constexpr std::size_t kPurchasedAt = offset_of("purchased_cards");
constexpr std::size_t kNobleCountAt = offset_of("noble_count");
constexpr std::size_t kReserveTierAt = offset_of("reserve_tier");
constexpr std::size_t kReserveConcealedAt = offset_of("reserve_concealed");
constexpr std::size_t kReserveCardAt = offset_of("reserve_card_id");
constexpr std::size_t kUnknownBytes = 12;

[[noreturn]] void reject(const std::string& message) { throw std::invalid_argument(message); }

void require_valid(const Observation& observation, const Catalog& catalog) {
    if (const ValidationResult result = validate_observation(observation, catalog); !result) {
        reject("invalid observation: " + result.message);
    }
}

template <typename Id>
Json optional_json(const Id& value) { return value ? Json(*value) : Json(); }

template <typename Container>
Json array_json(const Container& values) {
    Json::Array out;
    out.reserve(values.size());
    for (const auto value : values) out.emplace_back(value);
    return Json(std::move(out));
}

template <typename Container>
Json optional_ids_json(const Container& ids, const std::size_t count) {
    Json::Array out;
    out.reserve(count);
    for (std::size_t index = 0; index < count; ++index) out.push_back(optional_json(ids[index]));
    return Json(std::move(out));
}

const Json::Array& items(const Json& value, const std::size_t size, const char* what) {
    const Json::Array& array = value.as_array(what);
    if (array.size() != size) reject(std::string(what) + " has the wrong length");
    return array;
}

template <std::size_t N>
std::array<std::uint8_t, N> counts(const Json& value, const char* what) {
    std::array<std::uint8_t, N> out{};
    const Json::Array& array = items(value, N, what);
    for (std::size_t index = 0; index < N; ++index) {
        out[index] = static_cast<std::uint8_t>(array[index].as_uint(what, 8));
    }
    return out;
}

OptionalCardId optional_id(const Json& value, const char* what) {
    if (value.is_null()) return std::nullopt;
    return static_cast<std::uint16_t>(value.as_uint(what, 8));
}

}  // namespace

Observation seat_observation(
    const Decision& decision, const std::uint8_t observer, const std::uint32_t max_game_plies) {
    return {Decision{observe(decision.state, observer), decision.phase}, observer, max_game_plies};
}

Observation public_observation(const Decision& decision, const std::uint32_t max_game_plies) {
    return {Decision{observe_public(decision.state), decision.phase}, std::nullopt, max_game_plies};
}

ValidationResult validate_observation(const Observation& observation, const Catalog& catalog) {
    const State& state = observation.decision.state;
    ValidationResult result = detail::validate_decision_state(
        observation.decision, observation.max_game_plies, catalog, /*allow_terminal=*/true);
    if (!result) return result;
    if (observation.observer && *observation.observer >= state.player_count) {
        return ValidationResult{false, "observer seat is out of range"};
    }
    if (observation.observer ? !observed_by(state, *observation.observer) : !observed_publicly(state)) {
        return ValidationResult{false, "the state is not its observer's knowledge"};
    }
    return result;
}

void encode_observation(
    const Observation& observation, const std::span<std::uint8_t, kObservationBytes> out) noexcept {
    const State& state = observation.decision.state;
    std::fill(out.begin(), out.end(), std::uint8_t{0});
    out[kVersionAt] = kObservationVersion;
    out[kPlayerCountAt] = state.player_count;
    out[kObserverAt] = observation.observer.value_or(kObservationAbsent);
    out[kPhaseAt] = static_cast<std::uint8_t>(observation.decision.phase);
    for (std::size_t byte = 0; byte < 4; ++byte) {
        out[kMaxGamePliesAt + byte] = static_cast<std::uint8_t>(observation.max_game_plies >> (8 * byte));
        out[kGamePlyAt + byte] = static_cast<std::uint8_t>(state.game_ply >> (8 * byte));
    }
    out[kCurrentPlayerAt] = state.current_player;
    out[kStartingPlayerAt] = state.starting_player;
    out[kEndgameTriggerAt] = state.endgame_trigger_player.raw();
    std::copy(state.bank_tokens.begin(), state.bank_tokens.end(), out.begin() + kBankAt);
    for (std::size_t slot = 0; slot < kMaxVisibleNobles; ++slot) out[kNoblesAt + slot] = state.noble_ids[slot].raw();
    for (std::size_t slot = 0; slot < kMarketSlotCount; ++slot) {
        out[kMarketAt + slot] = state.market_card_ids[slot].raw();
    }
    const auto& words = state.unknown_card_ids.words();
    for (std::size_t byte = 0; byte < kUnknownBytes; ++byte) {
        out[kUnknownAt + byte] = static_cast<std::uint8_t>(words[byte / 8] >> (8 * (byte % 8)));
    }
    for (std::size_t seat = 0; seat < kMaxPlayers; ++seat) {
        const PlayerState& player = state.players[seat];
        std::copy(player.tokens.begin(), player.tokens.end(), out.begin() + kTokensAt + seat * kTokenColorCount);
        std::copy(player.bonuses.begin(), player.bonuses.end(), out.begin() + kBonusesAt + seat * kGemColorCount);
        out[kPrestigeAt + 2 * seat] = static_cast<std::uint8_t>(player.prestige);
        out[kPrestigeAt + 2 * seat + 1] = static_cast<std::uint8_t>(player.prestige >> 8);
        out[kPurchasedAt + seat] = player.purchased_cards;
        out[kNobleCountAt + seat] = player.noble_count;
        for (std::size_t slot = 0; slot < kReserveSlotsPerPlayer; ++slot) {
            const ReserveSlot& reserve = player.reserves[slot];
            const std::size_t at = seat * kReserveSlotsPerPlayer + slot;
            out[kReserveCardAt + at] = reserve ? reserve->card_id.raw() : kObservationAbsent;
            if (!reserve) continue;
            out[kReserveTierAt + at] = reserve->tier;
            out[kReserveConcealedAt + at] = reserve->concealed ? 1 : 0;
        }
    }
}

Observation decode_observation(const std::span<const std::uint8_t> bytes, const Catalog& catalog) {
    if (bytes.size() != kObservationBytes) {
        reject("an observation is " + std::to_string(kObservationBytes) + " bytes");
    }
    if (bytes[kVersionAt] != kObservationVersion) reject("unknown observation version");
    for (std::size_t field = 1; field < kObservationFields.size(); ++field) {
        for (std::size_t at = field_end(kObservationFields[field - 1]); at < kObservationFields[field].offset; ++at) {
            if (bytes[at] != 0) reject("unused observation bytes must be zero");
        }
    }
    Observation observation;
    State& state = observation.decision.state;
    state.player_count = bytes[kPlayerCountAt];
    if (!supported_player_count(state.player_count)) reject("player count is unsupported");
    if (bytes[kObserverAt] != kObservationAbsent) observation.observer = bytes[kObserverAt];
    if (bytes[kPhaseAt] > static_cast<std::uint8_t>(DecisionPhase::Cleanup)) reject("unknown decision phase");
    observation.decision.phase = static_cast<DecisionPhase>(bytes[kPhaseAt]);
    for (std::size_t byte = 0; byte < 4; ++byte) {
        observation.max_game_plies |= static_cast<std::uint32_t>(bytes[kMaxGamePliesAt + byte]) << (8 * byte);
        state.game_ply |= static_cast<std::uint32_t>(bytes[kGamePlyAt + byte]) << (8 * byte);
    }
    state.current_player = bytes[kCurrentPlayerAt];
    state.starting_player = bytes[kStartingPlayerAt];
    if (bytes[kEndgameTriggerAt] != kObservationAbsent) {
        state.endgame_triggered = true;
        state.endgame_trigger_player = bytes[kEndgameTriggerAt];
    }
    std::copy_n(bytes.begin() + kBankAt, kTokenColorCount, state.bank_tokens.begin());
    for (std::size_t slot = 0; slot < kMaxVisibleNobles; ++slot) {
        if (bytes[kNoblesAt + slot] != kObservationAbsent) state.noble_ids[slot] = bytes[kNoblesAt + slot];
    }
    for (std::size_t slot = 0; slot < kMarketSlotCount; ++slot) {
        if (bytes[kMarketAt + slot] != kObservationAbsent) state.market_card_ids[slot] = bytes[kMarketAt + slot];
    }
    for (std::uint16_t id = 0; id < 8 * kUnknownBytes; ++id) {
        if (((bytes[kUnknownAt + id / 8] >> (id % 8)) & 1U) == 0) continue;
        if (id >= kCardCount) reject("unknown card id is out of range");
        state.unknown_card_ids.insert(id);
    }
    for (std::size_t seat = 0; seat < kMaxPlayers; ++seat) {
        PlayerState& player = state.players[seat];
        std::copy_n(bytes.begin() + kTokensAt + seat * kTokenColorCount, kTokenColorCount, player.tokens.begin());
        std::copy_n(bytes.begin() + kBonusesAt + seat * kGemColorCount, kGemColorCount, player.bonuses.begin());
        player.prestige = static_cast<std::uint16_t>(
            bytes[kPrestigeAt + 2 * seat] | (bytes[kPrestigeAt + 2 * seat + 1] << 8));
        player.purchased_cards = bytes[kPurchasedAt + seat];
        player.noble_count = bytes[kNobleCountAt + seat];
        for (std::size_t slot = 0; slot < kReserveSlotsPerPlayer; ++slot) {
            const std::size_t at = seat * kReserveSlotsPerPlayer + slot;
            const std::uint8_t tier = bytes[kReserveTierAt + at];
            const std::uint8_t concealed = bytes[kReserveConcealedAt + at];
            const std::uint8_t card = bytes[kReserveCardAt + at];
            if (tier == 0) {
                if (concealed != 0 || card != kObservationAbsent) reject("an empty reserve slot holds a card");
                continue;
            }
            if (concealed > 1) reject("reserve concealment is a flag");
            player.reserves[slot] = Reserve{
                tier, card == kObservationAbsent ? OptionalCardId{} : OptionalCardId{card}, concealed == 1};
        }
    }
    require_valid(observation, catalog);
    return observation;
}

Json observation_json(const Observation& observation) {
    const State& state = observation.decision.state;
    Json::Array players;
    for (const PlayerState& player : seated(state)) {
        Json::Array reserves;
        for (const ReserveSlot& reserve : player.reserves) {
            reserves.push_back(reserve ? Json(Json::Object{
                {"tier", Json(reserve->tier)},
                {"card_id", optional_json(reserve->card_id)},
                {"concealed", Json(reserve->concealed)},
            }) : Json());
        }
        players.push_back(Json(Json::Object{
            {"tokens", array_json(player.tokens)},
            {"bonuses", array_json(player.bonuses)},
            {"prestige", Json(player.prestige)},
            {"purchased_cards", Json(player.purchased_cards)},
            {"noble_count", Json(player.noble_count)},
            {"reserves", Json(std::move(reserves))},
        }));
    }
    return Json(Json::Object{
        {"observer", observation.observer ? Json(*observation.observer) : Json()},
        {"phase", Json(decision_phase_name(observation.decision.phase))},
        {"max_game_plies", Json(observation.max_game_plies)},
        {"game_ply", Json(state.game_ply)},
        {"current_player", Json(state.current_player)},
        {"starting_player", Json(state.starting_player)},
        {"endgame_trigger_player", optional_json(state.endgame_trigger_player)},
        {"bank_tokens", array_json(state.bank_tokens)},
        {"noble_ids", optional_ids_json(state.noble_ids, visible_noble_count(state.player_count))},
        {"market_card_ids", optional_ids_json(state.market_card_ids, kMarketSlotCount)},
        {"unknown_card_ids", array_json(state.unknown_card_ids)},
        {"players", Json(std::move(players))},
    });
}

Observation parse_observation(const Json& value, const Catalog& catalog) {
    value.closed({"observer", "phase", "max_game_plies", "game_ply", "current_player", "starting_player",
                  "endgame_trigger_player", "bank_tokens", "noble_ids", "market_card_ids",
                  "unknown_card_ids", "players"}, "observation");
    Observation observation;
    State& state = observation.decision.state;
    const Json::Array& players = value.at("players").as_array("players");
    if (players.size() < kMinPlayers || players.size() > kMaxPlayers) reject("player count is unsupported");
    state.player_count = static_cast<std::uint8_t>(players.size());
    if (const Json& observer = value.at("observer"); !observer.is_null()) {
        observation.observer = static_cast<std::uint8_t>(observer.as_uint("observer", 8));
    }
    const std::string& phase = value.at("phase").as_string("phase");
    if (phase == decision_phase_name(DecisionPhase::Main)) {
        observation.decision.phase = DecisionPhase::Main;
    } else if (phase == decision_phase_name(DecisionPhase::Cleanup)) {
        observation.decision.phase = DecisionPhase::Cleanup;
    } else {
        reject("unknown decision phase");
    }
    observation.max_game_plies = static_cast<std::uint32_t>(value.at("max_game_plies").as_uint("max_game_plies", 32));
    state.game_ply = static_cast<std::uint32_t>(value.at("game_ply").as_uint("game_ply", 32));
    state.current_player = static_cast<std::uint8_t>(value.at("current_player").as_uint("current_player", 8));
    state.starting_player = static_cast<std::uint8_t>(value.at("starting_player").as_uint("starting_player", 8));
    if (const Json& trigger = value.at("endgame_trigger_player"); !trigger.is_null()) {
        state.endgame_triggered = true;
        state.endgame_trigger_player = static_cast<std::uint8_t>(trigger.as_uint("endgame_trigger_player", 8));
    }
    state.bank_tokens = counts<kTokenColorCount>(value.at("bank_tokens"), "bank_tokens");
    const Json::Array& nobles =
        items(value.at("noble_ids"), visible_noble_count(state.player_count), "noble_ids");
    for (std::size_t slot = 0; slot < nobles.size(); ++slot) state.noble_ids[slot] = optional_id(nobles[slot], "noble id");
    const Json::Array& market = items(value.at("market_card_ids"), kMarketSlotCount, "market_card_ids");
    for (std::size_t slot = 0; slot < kMarketSlotCount; ++slot) {
        state.market_card_ids[slot] = optional_id(market[slot], "market card id");
    }
    std::optional<std::uint64_t> previous;
    for (const Json& id : value.at("unknown_card_ids").as_array("unknown_card_ids")) {
        const std::uint64_t card = id.as_uint("unknown card id", 8);
        if (card >= kCardCount || (previous && card <= *previous)) {
            reject("unknown card ids must ascend within the catalog");
        }
        state.unknown_card_ids.insert(static_cast<std::uint16_t>(card));
        previous = card;
    }
    for (std::size_t seat = 0; seat < players.size(); ++seat) {
        const Json& entry = players[seat];
        entry.closed({"tokens", "bonuses", "prestige", "purchased_cards", "noble_count", "reserves"}, "player");
        PlayerState& player = state.players[seat];
        player.tokens = counts<kTokenColorCount>(entry.at("tokens"), "tokens");
        player.bonuses = counts<kGemColorCount>(entry.at("bonuses"), "bonuses");
        player.prestige = static_cast<std::uint16_t>(entry.at("prestige").as_uint("prestige", 16));
        player.purchased_cards = static_cast<std::uint8_t>(entry.at("purchased_cards").as_uint("purchased_cards", 8));
        player.noble_count = static_cast<std::uint8_t>(entry.at("noble_count").as_uint("noble_count", 8));
        const Json::Array& reserves = items(entry.at("reserves"), kReserveSlotsPerPlayer, "reserves");
        for (std::size_t slot = 0; slot < kReserveSlotsPerPlayer; ++slot) {
            const Json& reserve = reserves[slot];
            if (reserve.is_null()) continue;
            reserve.closed({"tier", "card_id", "concealed"}, "reserve");
            player.reserves[slot] = Reserve{
                static_cast<std::uint8_t>(reserve.at("tier").as_uint("reserve tier", 8)),
                optional_id(reserve.at("card_id"), "reserve card id"),
                reserve.at("concealed").as_bool("concealed")};
        }
    }
    require_valid(observation, catalog);
    return observation;
}

}  // namespace splendor
