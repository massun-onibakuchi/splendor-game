#include "splendor/referee.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>
#include <string>

namespace splendor {
namespace {

// Recorded durations, as parse_time_control bounds them.
constexpr unsigned kDurationBits = 40;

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

EliminationCause parse_cause(const Json& value) {
    const std::string& name = value.as_string("elimination cause");
    if (name == elimination_cause_name(EliminationCause::Timeout)) return EliminationCause::Timeout;
    if (name == elimination_cause_name(EliminationCause::Forfeit)) return EliminationCause::Forfeit;
    reject("an elimination is a timeout or a forfeit");
}

}  // namespace

std::string_view elimination_cause_name(const EliminationCause cause) {
    switch (cause) {
        case EliminationCause::Timeout: return "timeout";
        case EliminationCause::Forfeit: return "forfeit";
    }
    throw std::invalid_argument("unknown elimination cause");
}

std::string_view refusal_name(const Refusal refusal) {
    switch (refusal) {
        case Refusal::Finished: return "finished";
        case Refusal::Stopped: return "stopped";
        case Refusal::TimedOut: return "timed_out";
        case Refusal::StaleDecision: return "stale_decision";
        case Refusal::NotActor: return "not_actor";
        case Refusal::IllegalKey: return "illegal_key";
    }
    throw std::invalid_argument("unknown refusal");
}

Referee::Referee(const Catalog& catalog, const GameSetup& setup, const std::optional<TimeControl> time_control)
    : episode_(catalog, setup.player_count, setup.max_game_plies, setup.setup_seed, setup.episode_seed) {
    if (time_control) clock_.emplace(*time_control, setup.player_count);
    if (const auto& terminal = episode_.terminal()) {
        finish(match_termination(terminal->reason), 0.0);
    } else if (clock_) {
        // The first pending decision's turn has started, stopped, as any later one does.
        clock_->record(episode_.current_player(), episode_.game_ply(), 0);
    }
}

bool Referee::eliminated(const std::uint8_t seat) const {
    if (seat >= episode_.player_count()) throw std::invalid_argument("seat is out of range");
    return std::any_of(eliminations_.begin(), eliminations_.end(),
                       [seat](const Elimination& elimination) { return elimination.seat == seat; });
}

std::int64_t Referee::elapsed_ms(const std::size_t decision) const { return elapsed_.at(decision); }

bool Referee::overtime(const std::size_t decision) const { return overtime_.at(decision); }

void Referee::run(const double now_ms) {
    if (finished()) throw std::logic_error("the game is over");
    running_ = true;
    if (clock_) clock_->run(episode_.current_player(), episode_.game_ply(), now_ms);
}

void Referee::stop(const double now_ms) {
    running_ = false;
    if (clock_) clock_->stop(now_ms);
}

bool Referee::adjudicate(const double now_ms) {
    // The clock's turn is always the pending decision's once it has started.
    if (finished() || !clock_ || !clock_->lost_on_time(now_ms)) return false;
    const std::uint8_t actor = episode_.current_player();
    if (eliminated(actor)) return false;
    eliminate(actor, EliminationCause::Timeout, now_ms);
    return true;
}

std::optional<Refusal> Referee::admit(const std::uint8_t seat, const std::size_t decision, const double now_ms) {
    if (seat >= episode_.player_count()) throw std::invalid_argument("seat is out of range");
    const bool timed_out = adjudicate(now_ms) && eliminations_.back().seat == seat;
    if (finished()) return Refusal::Finished;
    if (timed_out) return Refusal::TimedOut;
    if (!running_) return Refusal::Stopped;
    if (decision != this->decision()) return Refusal::StaleDecision;
    if (seat != episode_.current_player()) return Refusal::NotActor;
    return std::nullopt;
}

std::optional<Refusal> Referee::submit(
    const std::uint8_t seat, const std::size_t decision, const std::string_view key, const double now_ms) {
    if (const std::optional<Refusal> refusal = admit(seat, decision, now_ms)) return refusal;
    const std::vector<TurnChoice>& choices = episode_.legal_choices();
    const TurnChoice* found = nullptr;
    try {
        found = &find_choice(choices, key);
    } catch (const std::invalid_argument&) {
        return Refusal::IllegalKey;
    }
    decide(static_cast<std::size_t>(found - choices.data()), now_ms);
    return std::nullopt;
}

std::optional<Refusal> Referee::submit_index(
    const std::uint8_t seat, const std::size_t decision, const std::size_t choice, const double now_ms) {
    if (const std::optional<Refusal> refusal = admit(seat, decision, now_ms)) return refusal;
    if (choice >= episode_.legal_choices().size()) return Refusal::IllegalKey;
    decide(choice, now_ms);
    return std::nullopt;
}

void Referee::decide(const std::size_t choice, const double now_ms) {
    const std::uint32_t ply = episode_.game_ply();
    std::int64_t turn_used = 0;
    if (clock_) {
        const bool late = clock_->expired(now_ms);
        clock_->stop(now_ms);
        turn_used = clock_->used_ms(now_ms);
        elapsed_.push_back(turn_used - decision_start_ms_);
        overtime_.push_back(late);
    }
    episode_.select(choice);
    if (const auto& terminal = episode_.terminal()) {
        finish(match_termination(terminal->reason), now_ms);
        return;
    }
    // The same ply continues the actor's turn into CLEANUP.
    decision_start_ms_ = episode_.game_ply() == ply ? turn_used : 0;
    if (!clock_) return;
    if (running_) {
        clock_->run(episode_.current_player(), episode_.game_ply(), now_ms);
    } else {
        clock_->record(episode_.current_player(), episode_.game_ply(), static_cast<std::uint64_t>(decision_start_ms_));
    }
}

void Referee::eliminate(const std::uint8_t seat, const EliminationCause cause, const double now_ms) {
    std::optional<std::int64_t> elapsed;
    if (clock_ && seat == episode_.current_player()) elapsed = clock_->used_ms(now_ms) - decision_start_ms_;
    eliminations_.push_back({seat, cause, decision(), elapsed});
}

bool Referee::forfeit(const std::uint8_t seat, const double now_ms) {
    if (seat >= episode_.player_count()) throw std::invalid_argument("seat is out of range");
    adjudicate(now_ms);
    if (finished() || eliminated(seat)) return false;
    eliminate(seat, EliminationCause::Forfeit, now_ms);
    return true;
}

void Referee::end(const double now_ms) {
    if (finished()) throw std::logic_error("the game is over");
    adjudicate(now_ms);
    finish(MatchTermination::Ended, now_ms);
}

void Referee::finish(const MatchTermination reason, const double now_ms) {
    running_ = false;
    if (clock_) clock_->stop(now_ms);
    std::array<std::uint8_t, kMaxPlayers> order{};
    for (std::size_t index = 0; index < eliminations_.size(); ++index) {
        order[eliminations_[index].seat] = static_cast<std::uint8_t>(index + 1);
    }
    result_ = match_result(episode_.world().state, reason, order);
}

Json Referee::record(const std::optional<double> now_ms) const {
    const bool pending = clock_ && !episode_.is_terminal();
    if (pending && clock_->running() && !now_ms) throw std::logic_error("a running clock's record needs the time");
    Json::Array decisions;
    decisions.reserve(decision());
    for (std::size_t index = 0; index < decision(); ++index) {
        decisions.emplace_back(choice_key(episode_.decided_choice(index)));
    }
    Json elapsed;
    if (clock_) elapsed = Json(Json::Array(elapsed_.begin(), elapsed_.end()));
    Json::Array eliminations;
    for (const Elimination& elimination : eliminations_) {
        eliminations.push_back(Json(Json::Object{
            {"seat", Json(elimination.seat)},
            {"cause", Json(elimination_cause_name(elimination.cause))},
            {"decision", Json(elimination.decision)},
            {"elapsed_ms", elimination.elapsed_ms ? Json(*elimination.elapsed_ms) : Json()},
        }));
    }
    const Catalog& catalog = episode_.catalog();
    return Json(Json::Object{
        {"record_contract", Json(kGameRecordContract)},
        {"game_contract", Json(game_contract(episode_.player_count()))},
        {"staged_action_contract", Json(kStagedActionContract)},
        {"seed_contract", Json(kSeedContract)},
        {"catalog", Json(Json::Object{
            {"contract", Json(catalog.contract())}, {"payload_sha256", Json(catalog.payload_sha256())}})},
        {"player_count", Json(episode_.player_count())},
        {"max_game_plies", Json(episode_.max_game_plies())},
        {"setup_seed", Json(std::to_string(episode_.setup_seed()))},
        {"episode_seed", Json(std::to_string(episode_.episode_seed()))},
        {"time_control", clock_ ? time_control_json(clock_->control()) : Json()},
        {"decisions", Json(std::move(decisions))},
        {"elapsed_ms", std::move(elapsed)},
        {"eliminations", Json(std::move(eliminations))},
        {"pending_elapsed_ms",
         pending ? Json(clock_->used_ms(now_ms.value_or(0.0)) - decision_start_ms_) : Json()},
        {"result", result_ ? match_result_json(*result_) : Json()},
    });
}

std::unique_ptr<Referee> Referee::restore(const Catalog& catalog, const Json& record) {
    record.closed({"record_contract", "game_contract", "staged_action_contract", "seed_contract", "catalog",
                   "player_count", "max_game_plies", "setup_seed", "episode_seed", "time_control", "decisions",
                   "elapsed_ms", "eliminations", "pending_elapsed_ms", "result"},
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
    const Json& control = record.at("time_control");
    auto referee = std::make_unique<Referee>(
        catalog,
        GameSetup{players,
                  static_cast<std::uint32_t>(record.at("max_game_plies").as_uint("max_game_plies", 32, true)),
                  seed(record.at("setup_seed"), "setup_seed"), seed(record.at("episode_seed"), "episode_seed")},
        control.is_null() ? std::nullopt : std::optional<TimeControl>(parse_time_control(control)));
    referee->replay(record);
    return referee;
}

// Rebuild the game, its eliminations and its clock, stopped, from recorded facts; recorded times may
// only grow within a decision and must agree with every timeout, elimination and in-time decision.
void Referee::replay(const Json& record) {
    const bool timed = clock_.has_value();
    const Json::Array& keys = record.at("decisions").as_array("decisions");
    const Json& charged = record.at("elapsed_ms");
    if (timed == charged.is_null()) reject("decision times are recorded exactly for timed games");
    const Json::Array* times = timed ? &charged.as_array("elapsed_ms") : nullptr;
    if (times && times->size() != keys.size()) reject("a timed record times every decision");
    std::uint64_t floor = 0;
    const auto spend = [&](const Json& value, const char* what) {
        const std::uint64_t elapsed = value.as_uint(what, kDurationBits);
        if (elapsed < floor) reject(std::string(what) + " runs backwards within its decision");
        floor = elapsed;
        clock_->record(episode_.current_player(), episode_.game_ply(),
                       static_cast<std::uint64_t>(decision_start_ms_) + elapsed);
    };
    const Json::Array& dropouts = record.at("eliminations").as_array("eliminations");
    std::size_t next = 0;
    const auto eliminate_at = [&](const std::size_t position) {
        for (; next < dropouts.size(); ++next) {
            const Json& entry = dropouts[next];
            entry.closed({"seat", "cause", "decision", "elapsed_ms"}, "elimination");
            const std::uint64_t at = entry.at("decision").as_uint("elimination decision");
            if (at < position) reject("eliminations follow play order");
            if (at > position) return;
            if (finished()) reject("an elimination follows the end of the game");
            const auto seat = static_cast<std::uint8_t>(entry.at("seat").as_uint("eliminated seat", 8));
            if (seat >= episode_.player_count() || eliminated(seat)) reject("an elimination names a seat out of play");
            const EliminationCause cause = parse_cause(entry.at("cause"));
            const bool actor = seat == episode_.current_player();
            const Json& spent = entry.at("elapsed_ms");
            if ((timed && actor) == spent.is_null()) {
                reject("elimination time is recorded exactly for a timed game's pending actor");
            }
            if (timed && actor) {
                spend(spent, "elimination elapsed_ms");
                if ((cause == EliminationCause::Timeout) != clock_->lost_on_time(0.0)) {
                    reject(cause == EliminationCause::Timeout ? "a timeout precedes its seat's deadline"
                                                              : "a forfeit follows its seat's timeout");
                }
            } else if (cause == EliminationCause::Timeout) {
                reject("only a timed game's pending actor times out");
            }
            eliminate(seat, cause, 0.0);
        }
    };
    eliminate_at(0);
    for (std::size_t index = 0; index < keys.size(); ++index) {
        const std::string label = "decision " + std::to_string(index);
        if (finished()) reject(label + " follows the end of the game");
        const std::vector<TurnChoice>& choices = episode_.legal_choices();
        const TurnChoice* found = nullptr;
        try {
            found = &find_choice(choices, keys[index].as_string("decision key"));
        } catch (const std::invalid_argument&) {
            reject(label + " is not legal at its position");
        }
        if (timed) {
            spend((*times)[index], "elapsed_ms");
            if (!eliminated(episode_.current_player()) && clock_->lost_on_time(0.0)) {
                reject(label + " comes after its seat's time ran out");
            }
        }
        floor = 0;
        decide(static_cast<std::size_t>(found - choices.data()), 0.0);
        eliminate_at(index + 1);
    }
    if (next != dropouts.size()) reject("eliminations follow play order");
    const Json& pending = record.at("pending_elapsed_ms");
    const bool open = timed && !episode_.is_terminal();
    if (open == pending.is_null()) reject("pending time is recorded exactly for a timed game left at a decision");
    if (open) spend(pending, "pending_elapsed_ms");
    const Json& logged = record.at("result");
    // An early end adjudicates time first, live and replayed alike.
    if (!finished() && !logged.is_null()) end(0.0);
    if (!(logged == (result_ ? match_result_json(*result_) : Json()))) {
        reject("the record's result is not its replayed game's");
    }
}

}  // namespace splendor
