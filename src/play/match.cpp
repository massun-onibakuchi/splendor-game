#include "splendor/play/match.hpp"

#include "splendor/play/render.hpp"
#include "splendor/seed.hpp"
#include "splendor/sha256.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace splendor::play {
std::string_view kind_name(const SeatKind kind) { return kind == SeatKind::Human ? "human" : "agent"; }

std::string_view job_name(const JobKind kind) {
    switch (kind) {
        case JobKind::Move: return "move";
        case JobKind::Ponder: return "ponder";
        case JobKind::Review: return "review";
        case JobKind::Grade: return "grade";
    }
    return {};
}

namespace {

[[noreturn]] void reject(const std::string& message) { throw std::invalid_argument(message); }

bool safe_identity(const std::string_view text) {
    return !text.empty() && std::all_of(text.begin(), text.end(), [](const char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.'
            || c == '_' || c == '-';
    });
}

Json agent_report(const Job& job, const std::string_view report) {
    Json value = Json::parse(report);
    value.as_object("an agent report");
    const auto kind = job.kind == JobKind::Review
        ? (job.root_actor == job.seat ? JobKind::Move : JobKind::Ponder) : job.kind;
    value.set("kind", job_name(kind));
    value.set("seat", job.seat);
    value.set("actor", job.root_actor);
    value.set("concealed", job.concealed);
    return value;
}

std::string_view status_name(const MatchStatus status) {
    switch (status) {
        case MatchStatus::Ready: return "ready";
        case MatchStatus::Running: return "running";
        case MatchStatus::Paused: return "paused";
        case MatchStatus::Finished: return "finished";
    }
    return {};
}

std::string duration_text(const std::uint64_t ms) {
    return ms % 1000 == 0 ? std::to_string(ms / 1000) + " s" : std::to_string(ms) + " ms";
}

std::string time_control_text(const TimeControl& control) {
    return duration_text(control.initial_ms) + " + " + duration_text(control.increment_ms) + " per turn, "
        + (control.timeout == TimeoutRule::Eliminate ? "out of time loses" : "late decisions marked");
}

// UTC conversion without shared C library state.
struct Utc {
    std::string iso;      // 2026-11-14T11:35:02Z
    std::string compact;  // 20261114T113502123Z
};

Utc utc(const std::uint64_t unix_ms) {
    const std::int64_t seconds = static_cast<std::int64_t>(unix_ms / 1000);
    const std::int64_t days = seconds / 86400;
    const std::int64_t of_day = seconds % 86400;
    // Howard Hinnant's civil_from_days.
    const std::int64_t z = days + 719468;
    const std::int64_t era = z / 146097;
    const std::int64_t doe = z - era * 146097;
    const std::int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const std::int64_t mp = (5 * doy + 2) / 153;
    const std::int64_t day = doy - (153 * mp + 2) / 5 + 1;
    const std::int64_t month = mp < 10 ? mp + 3 : mp - 9;
    const std::int64_t year = yoe + era * 400 + (month <= 2 ? 1 : 0);
    char iso[32];
    char compact[32];
    std::snprintf(iso, sizeof iso, "%04lld-%02lld-%02lldT%02lld:%02lld:%02lldZ", static_cast<long long>(year),
                  static_cast<long long>(month), static_cast<long long>(day),
                  static_cast<long long>(of_day / 3600), static_cast<long long>(of_day / 60 % 60),
                  static_cast<long long>(of_day % 60));
    std::snprintf(compact, sizeof compact, "%04lld%02lld%02lldT%02lld%02lld%02lld%03lluZ",
                  static_cast<long long>(year), static_cast<long long>(month), static_cast<long long>(day),
                  static_cast<long long>(of_day / 3600), static_cast<long long>(of_day / 60 % 60),
                  static_cast<long long>(of_day % 60), static_cast<unsigned long long>(unix_ms % 1000));
    return {iso, compact};
}

// Archives name files by game id, so seat identities enter through a digest: the id stays
// 37 characters plus the seed whatever the seat count or identity length.
std::string game_id_of(const MatchSettings& settings, const std::string& compact) {
    Sha256 seats;
    for (const Seat& seat : settings.seats) seats.update(seat.identity).update("\n");
    return compact + '-' + Sha256::hex(seats.finish()).substr(0, 16) + '-' + std::to_string(settings.seed);
}

// Embed pre-rendered boards without parsing.
void raw_member(std::string& out, const std::string_view key, const std::string_view raw) {
    if (out.size() > 1) out += ',';
    append_quoted(out, key);
    out += ':';
    out += raw;
}
void member(std::string& out, const std::string_view key, const Json& value) {
    if (out.size() > 1) out += ',';
    append_quoted(out, key);
    out += ':';
    value.dump_to(out);
}

std::uint8_t player_count_key(const std::string& key) {
    const auto seats = key.size() == 1 ? static_cast<std::uint8_t>(key[0] - '0') : std::uint8_t{0};
    if (!supported_player_count(seats)) reject("a game's key is a seat count from two to four");
    return seats;
}

}  // namespace

const GameRules& MatchHost::game(const std::size_t seats) const {
    const auto found = seats > kMaxPlayers ? games.end() : games.find(static_cast<std::uint8_t>(seats));
    if (found == games.end()) reject("this host offers no " + std::to_string(seats) + "-player games");
    return found->second;
}

MatchHost parse_host(const Json& description) {
    description.closed({"log_contract", "games", "actors"}, "match host");
    MatchHost host{description.at("log_contract").as_string("log_contract"), {}, {}};
    for (const auto& [key, rules] : description.at("games").as_object("games")) {
        rules.closed({"max_game_plies", "conditions"}, "game rules");
        host.games[player_count_key(key)] = GameRules{
            static_cast<std::uint32_t>(rules.at("max_game_plies").as_uint("max_game_plies", 32, true)),
            rules.at("conditions")};
    }
    if (host.games.empty()) reject("a match host offers at least one seat count");
    for (const Json& actor : description.at("actors").as_array("actors")) {
        actor.closed({"name", "identity", "summary", "player_counts"}, "actor");
        std::vector<std::uint8_t> counts;
        for (const Json& count : actor.at("player_counts").as_array("player_counts")) {
            const auto seats = static_cast<std::uint8_t>(count.as_uint("player count", 8));
            if (!host.games.contains(seats)) reject("an actor plays only seat counts its host offers");
            counts.push_back(seats);
        }
        if (counts.empty()) reject("an actor plays at least one seat count");
        host.actors.push_back({actor.at("name").as_string("name"), actor.at("identity").as_string("identity"),
                               actor.at("summary"), std::move(counts)});
    }
    return host;
}

MatchSettings parse_settings(const Json& request, const MatchHost& host) {
    request.closed({"seats", "time_control", "show_analysis", "seed"}, "match settings");
    MatchSettings settings;
    const Json::Array& seats = request.at("seats").as_array("seats");
    static_cast<void>(host.game(seats.size()));  // Reject unsupported counts.
    for (const Json& raw : seats) {
        const std::string& kind = raw.at("kind").as_string("seat kind");
        Seat seat;
        if (kind == "human") {
            raw.closed({"kind"}, "human seat");
            seat.kind = SeatKind::Human;
            seat.name = "Human";
            seat.identity = "human";
        } else if (kind == "agent") {
            raw.closed({"kind", "actor", "ponder"}, "agent seat");
            const std::string& name = raw.at("actor").as_string("actor");
            const auto offered = std::find_if(host.actors.begin(), host.actors.end(),
                [&name](const Actor& actor) { return actor.name == name; });
            if (offered == host.actors.end()) reject("unknown actor: " + name);
            if (std::find(offered->player_counts.begin(), offered->player_counts.end(), seats.size())
                == offered->player_counts.end()) {
                reject(name + " does not play " + std::to_string(seats.size()) + "-player games");
            }
            seat.kind = SeatKind::Agent;
            seat.name = offered->name;
            seat.identity = offered->identity;
            seat.actor = offered->summary;
            seat.ponder = raw.at("ponder").as_bool("ponder");
            if (!safe_identity(seat.identity)) reject("an actor identity is [A-Za-z0-9._-]+");
        } else {
            reject("seat kind must be human or agent");
        }
        settings.seats.push_back(std::move(seat));
    }
    // Disambiguate duplicate names in seat order (Human 1, A #1).
    std::vector<std::string> names;
    for (const Seat& seat : settings.seats) names.push_back(seat.name);
    for (std::size_t index = 0; index < names.size(); ++index) {
        if (std::count(names.begin(), names.end(), names[index]) == 1) continue;
        Seat& seat = settings.seats[index];
        const auto order = std::count(names.begin(), names.begin() + static_cast<std::ptrdiff_t>(index), names[index]) + 1;
        seat.name += (seat.kind == SeatKind::Human ? " " : " #") + std::to_string(order);
    }
    const Json& seed = request.at("seed");
    // Use decimal strings for lossless browser uint64s.
    if (seed.is_string()) {
        const std::string& text = seed.as_string("seed");
        if (text.empty() || text.size() > 20
            || !std::all_of(text.begin(), text.end(), [](const char c) { return c >= '0' && c <= '9'; })) {
            reject("seed must be a uint64");
        }
        settings.seed = Json::parse(text).as_uint("seed");
    } else {
        settings.seed = seed.as_uint("seed");
    }
    settings.time_control = parse_time_control(request.at("time_control"));
    settings.show_analysis = request.at("show_analysis").as_bool("show_analysis");
    return settings;
}

Match::Match(const Catalog& catalog, MatchHost host, MatchSettings settings, std::string game_id,
             std::string started_at, std::shared_ptr<Referee> referee)
    : catalog_(catalog),
      host_(std::move(host)),
      settings_(std::move(settings)),
      game_id_(std::move(game_id)),
      started_at_(std::move(started_at)),
      referee_(std::move(referee)),
      rendered_(settings_.seats.size()),
      move_work_(settings_.seats.size()),
      ponder_work_(settings_.seats.size()) {
    nobles_.resize(settings_.seats.size());
    purchases_.resize(settings_.seats.size());
}

Match::Match(const Catalog& catalog, MatchHost host, MatchSettings settings, const std::uint64_t unix_ms)
    : Match(catalog, std::move(host), std::move(settings), {}, {}, nullptr) {
    referee_ = std::make_shared<Referee>(
        catalog_,
        GameSetup{static_cast<std::uint8_t>(settings_.seats.size()), game().max_game_plies,
                  derive64(settings_.seed, kSetupSeedDomain), derive64(settings_.seed, kEpisodeSeedDomain)},
        settings_.time_control);
    const Utc now = utc(unix_ms);
    started_at_ = now.iso;
    game_id_ = game_id_of(settings_, now.compact);
    present();
    history_.push_back(Snapshot{episode().world(), episode().terminal()});
}

std::unique_ptr<Match> Match::restore(const Catalog& catalog, MatchHost host, const Json& log) {
    if (log.at("log_contract").as_string("log_contract") != host.log_contract) {
        reject("not a " + host.log_contract + " log");
    }
    if (log.at("log_schema").as_string("log_schema") != kMatchLogSchema) {
        reject("not a " + std::string(kMatchLogSchema) + " log");
    }
    log.closed({"log_contract", "log_schema", "game_id", "started_at", "seed", "show_analysis", "seats",
                "conditions", "pauses", "record", "reports"}, "match log");
    const Json& record = log.at("record");
    Json seats = Json::array();
    for (const Json& logged : log.at("seats").as_array("seats")) {
        if (logged.at("kind").as_string("seat kind") == "human") {
            seats.push(Json(Json::Object{{"kind", "human"}}));
            continue;
        }
        const std::string& identity = logged.at("identity").as_string("identity");
        const auto offered = std::find_if(host.actors.begin(), host.actors.end(),
            [&identity](const Actor& actor) { return actor.identity == identity; });
        if (offered == host.actors.end()) reject("this host does not offer the actor " + identity);
        seats.push(Json(Json::Object{
            {"kind", "agent"}, {"actor", Json(offered->name)}, {"ponder", logged.at("ponder")}}));
    }
    MatchSettings settings = parse_settings(Json(Json::Object{
        {"seats", std::move(seats)}, {"time_control", record.at("time_control")},
        {"show_analysis", log.at("show_analysis")}, {"seed", log.at("seed")}}), host);
    // The record proves the game, its clock and its result; the host's cap and seed must match it.
    std::shared_ptr<Referee> referee = Referee::restore(catalog, record);
    const TurnEpisode& episode = referee->episode();
    if (episode.player_count() != settings.seats.size()
        || episode.max_game_plies() != host.game(settings.seats.size()).max_game_plies) {
        reject("the log was played under different rules");
    }
    if (episode.setup_seed() != derive64(settings.seed, kSetupSeedDomain)
        || episode.episode_seed() != derive64(settings.seed, kEpisodeSeedDomain)) {
        reject("the record's seeds are not its match seed's");
    }
    // This host ends a game at its first elimination, a timeout.
    const std::vector<Elimination>& eliminations = referee->eliminations();
    if (!eliminations.empty()
        && (eliminations.size() > 1 || eliminations[0].cause != EliminationCause::Timeout
            || eliminations[0].decision != episode.decided() || !referee->result()
            || referee->result()->reason != MatchTermination::Ended)) {
        reject("this host ends the game when a seat runs out of time");
    }
    std::unique_ptr<Match> match(new Match(
        catalog, std::move(host), std::move(settings), log.at("game_id").as_string("game_id"),
        log.at("started_at").as_string("started_at"), std::move(referee)));
    if (!safe_identity(match->game_id_)) reject("invalid game id");
    const Json::Array& reports = log.at("reports").as_array("reports");
    if (reports.size() != episode.decided()) reject("the log reports every decision");
    for (const Json& report : reports) {
        report.closed({"search", "ponder"}, "decision reports");
        match->reports_.push_back({report.at("search"), report.at("ponder")});
        if (!report.at("search").is_null()) match->last_search_ = report.at("search");
    }
    match->present();
    for (std::size_t decision = 0; decision < episode.decided(); ++decision) {
        match->history_.push_back(Snapshot{episode.decided_world(decision), std::nullopt});
    }
    match->history_.push_back(Snapshot{episode.world(), episode.terminal()});
    match->pauses_ = log.at("pauses").as_uint("pauses");
    match->status_ = match->referee_->finished() ? MatchStatus::Finished : MatchStatus::Paused;
    match->touch();
    return match;
}

// Commands

void Match::start(const double now_ms) {
    if (status_ != MatchStatus::Ready) reject("the match has already started");
    status_ = MatchStatus::Running;
    referee_->run(now_ms);
    advance(now_ms);
}

void Match::pause(const double now_ms) {
    expire(now_ms);
    if (status_ != MatchStatus::Running) reject("only a running match can pause");
    halt();
    referee_->stop(now_ms);
    status_ = MatchStatus::Paused;
    ++pauses_;
    touch();
}

void Match::resume(const double now_ms) {
    if (status_ != MatchStatus::Paused) reject("only a paused match can resume");
    halt();
    status_ = MatchStatus::Running;
    error_.clear();
    referee_->run(now_ms);
    advance(now_ms);
}

void Match::close(const double now_ms) {
    expire(now_ms);
    halt();
    if (status_ == MatchStatus::Running) {
        referee_->stop(now_ms);
        status_ = MatchStatus::Paused;
    }
    touch();
}

void Match::play(const std::string_view action_key, const std::uint64_t submitted, const double now_ms) {
    expire(now_ms);
    if (status_ != MatchStatus::Running) reject("the match is not running");
    // Keys recur; revision binds the actual decision.
    if (submitted != revision()) reject("the decision has changed since this action was composed");
    const std::uint8_t actor = episode().current_player();
    if (settings_.seats[actor].kind != SeatKind::Human) reject("it is not a human seat's turn");
    // A refused key changes neither the game nor the ponder job.
    if (const std::optional<Refusal> refusal = referee_->submit(actor, revision(), action_key, now_ms)) {
        reject(*refusal == Refusal::IllegalKey ? std::string("illegal action for this decision")
                                               : "the referee refused the action: " + std::string(refusal_name(*refusal)));
    }
    Json ponder = !live_.is_null() && live_.at("kind").as_string("kind") == "ponder" ? std::move(live_) : Json();
    halt();
    decided(Json(), std::move(ponder));
    advance(now_ms);
}

void Match::analyze(const std::optional<std::size_t> position) {
    if (status_ != MatchStatus::Finished) reject("positions are analyzed once the game is over");
    if (position && *position >= history_.size()) reject("no such position");
    halt();
    review_ = Json();
    review_work_ = 0;
    ++version_;  // Display only.
    replay_.reset();
    if (!position) return;
    replay_ = replayed(*position);
    if (!replay_->is_terminal()) {
        // Prefer the reviewed actor, then the first agent.
        const std::uint8_t actor = replay_->current_player();
        std::optional<std::uint8_t> seat;
        if (settings_.seats[actor].kind == SeatKind::Agent) seat = actor;
        for (std::uint8_t other = 0; !seat && other < settings_.seats.size(); ++other) {
            if (settings_.seats[other].kind == SeatKind::Agent) seat = other;
        }
        if (seat) launch(JobKind::Review, *seat, 0, position);
    }
}

void Match::grade(const std::string_view actor) {
    if (status_ != MatchStatus::Paused && status_ != MatchStatus::Finished) {
        reject("pause the match to grade its decisions");
    }
    const auto offered = std::find_if(host_.actors.begin(), host_.actors.end(),
        [actor](const Actor& entry) { return entry.name == actor; });
    if (offered == host_.actors.end()) reject("unknown actor: " + std::string(actor));
    const auto& counts = offered->player_counts;
    if (std::find(counts.begin(), counts.end(), settings_.seats.size()) == counts.end()) {
        reject(offered->name + " does not play " + std::to_string(settings_.seats.size()) + "-player games");
    }
    halt();
    error_.clear();
    review_ = Json();
    if (analyst_ != offered->name) {
        analyst_ = offered->name;
        grades_.clear();
    }
    if (status_ == MatchStatus::Paused) settings_.show_analysis = true;
    touch();
    grade_next();
}

void Match::stop_grading() {
    if (job_ && job_->kind == JobKind::Grade) halt();
}

void Match::grade_next() {
    grade_ = Json();
    const std::size_t position = grades_.size();
    if (position == episode().decided()) return;
    replay_ = replayed(position);
    launch(JobKind::Grade, replay_->current_player(), 0, position);
    job_->played = choice_key(episode().decided_choice(position));
}

std::shared_ptr<TurnEpisode> Match::replayed(const std::size_t position) const {
    auto episode = std::make_shared<TurnEpisode>(
        catalog_, static_cast<std::uint8_t>(settings_.seats.size()), game().max_game_plies,
        this->episode().setup_seed(), this->episode().episode_seed());
    for (std::size_t decision = 0; decision < position; ++decision) {
        episode->select(choice_key(this->episode().decided_choice(decision)));
    }
    return episode;
}

// Jobs

std::shared_ptr<const TurnEpisode> Match::job_episode() const {
    if (!job_) throw std::logic_error("no job is due");
    if (job_->kind == JobKind::Review || job_->kind == JobKind::Grade) return replay_;
    // Share the referee's ownership so the episode outlives a replaced match.
    return std::shared_ptr<const TurnEpisode>(referee_, &referee_->episode());
}

void Match::publish(const std::uint64_t job, const std::string_view report, const std::uint64_t simulations) {
    if (!job_ || job_->id != job) return;
    Json value = agent_report(*job_, report);
    switch (job_->kind) {
        case JobKind::Review:
            review_work_ += simulations;
            value.set("position", Json(static_cast<std::uint64_t>(*job_->position)));
            value.set("simulations", Json(review_work_));
            review_ = std::move(value);
            break;
        case JobKind::Ponder:
            ponder_work_[job_->seat] += simulations;
            value.set("simulations", Json(ponder_work_[job_->seat]));
            live_ = std::move(value);
            break;
        case JobKind::Move:
            move_work_[job_->seat] += simulations;
            value.set("simulations", Json(move_work_[job_->seat]));
            live_ = std::move(value);
            break;
        case JobKind::Grade:
            value.set("position", Json(static_cast<std::uint64_t>(*job_->position)));
            value.set("played", Json(job_->played));
            grade_ = std::move(value);
            break;
    }
}

void Match::finish(const std::uint64_t job, const double now_ms) {
    if (!current_job(job, now_ms)) return;
    if (job_->kind == JobKind::Move) throw std::logic_error("a move job ends with its selection");
    const bool graded = job_->kind == JobKind::Grade;
    if (graded && grade_.is_null()) throw std::logic_error("a grade job ends with its report");
    halt();
    if (graded) {
        grades_.push_back(std::move(grade_));
        grade_next();
        return;
    }
    ++version_;
}

void Match::play_agent(
    const std::uint64_t job, const std::size_t choice, const std::optional<std::string_view> report,
    const double now_ms) {
    if (!current_job(job, now_ms)) return;
    if (job_->kind != JobKind::Move || job_->revision != revision()) {
        throw std::logic_error("only a current move job selects");
    }
    const Job finished = *job_;
    if (choice >= episode().legal_choices().size()) reject("agent selection is not a legal choice");
    // Parse before ending the job so malformed reports can fail it.
    Json search = report ? agent_report(finished, *report) : Json();
    halt();
    if (referee_->submit_index(finished.seat, revision(), choice, now_ms)) {
        throw std::logic_error("the referee refused a current move job");
    }
    if (report) {
        // root_visits can include inherited tree visits, unlike simulations spent.
        search.set("simulations", Json(move_work_[finished.seat]));
        search.set("pondered_simulations", Json(ponder_work_[finished.seat]));
        search.set("think_ms", Json(referee_->elapsed_ms(referee_->decision() - 1)));
    }
    last_search_ = search;
    move_work_[finished.seat] = 0;
    ponder_work_[finished.seat] = 0;
    decided(std::move(search), Json());
    advance(now_ms);
}

void Match::fail(const std::uint64_t job, const std::string_view error, const double now_ms) {
    if (!current_job(job, now_ms)) return;
    halt();
    error_ = "agent failed: " + std::string(error);
    if (status_ == MatchStatus::Running) {
        referee_->stop(now_ms);
        status_ = MatchStatus::Paused;
    }
    touch();
}

// Internals

void Match::touch() {
    ++version_;
    unsaved_ = unsaved_ || status_ != MatchStatus::Ready;
}

bool Match::take_unsaved() noexcept { return std::exchange(unsaved_, false); }

std::uint8_t Match::default_perspective() const noexcept {
    for (std::uint8_t seat = 0; seat < settings_.seats.size(); ++seat) {
        if (settings_.seats[seat].kind == SeatKind::Human) return seat;
    }
    return 0;
}

bool Match::current_job(const std::uint64_t id, const double now_ms) {
    // Stale completions cannot adjudicate the new clock.
    if (!job_ || job_->id != id) return false;
    expire(now_ms);
    return job_.has_value();
}

// This host ends the game when a seat runs out of time.
void Match::expire(const double now_ms) {
    if (status_ != MatchStatus::Running || !referee_->adjudicate(now_ms)) return;
    referee_->end(now_ms);
    advance(now_ms);
}

void Match::halt() {
    job_.reset();
    thinking_since_.reset();
}

void Match::advance(const double now_ms) {
    if (referee_->finished()) {
        halt();
        status_ = MatchStatus::Finished;
        touch();
        return;
    }
    const std::uint8_t actor = episode().current_player();
    if (!job_) {
        if (settings_.seats[actor].kind == SeatKind::Agent) {
            launch(JobKind::Move, actor, now_ms);
        } else {
            const auto seats = static_cast<std::uint8_t>(settings_.seats.size());
            for (std::uint8_t offset = 1; offset < seats; ++offset) {
                const auto seat = static_cast<std::uint8_t>((actor + offset) % seats);
                if (settings_.seats[seat].kind == SeatKind::Agent && settings_.seats[seat].ponder) {
                    launch(JobKind::Ponder, seat, now_ms);
                    break;
                }
            }
        }
    }
    touch();
}

bool Match::concealed_actor(const State& state, const std::uint8_t seat) const {
    return std::any_of(state.players[seat].reserves.begin(), state.players[seat].reserves.end(),
        [](const auto& reserve) { return reserve && reserve->concealed && reserve->card_id; });
}

void Match::launch(
    const JobKind kind, const std::uint8_t seat, const double now_ms, const std::optional<std::size_t> position) {
    const bool past = kind == JobKind::Review || kind == JobKind::Grade;
    const TurnEpisode& episode = past ? *replay_ : this->episode();
    const std::uint8_t actor = episode.current_player();
    job_ = Job{next_job_++, kind, seat, actor, revision(), position,
               concealed_actor(episode.world().state, actor), {}};
    // Draining the prior job charges the new move's clock.
    if (kind == JobKind::Move) thinking_since_ = now_ms;
}

void Match::decided(Json search, Json ponder) {
    reports_.push_back({std::move(search), std::move(ponder)});
    present();
    history_.push_back(Snapshot{episode().world(), episode().terminal()});
    live_ = Json();
    touch();
}

// A decision's chosen step carries its referee time and reports; history_index is the position
// each step leads to.
void Match::present() {
    referee_->drain_trace(trace_);
    for (const TurnTraceStep& step : trace_) {
        const TurnChoice& choice = step.choice;
        if (choice.is_main()
            && (choice.family() == PrimaryFamily::BuyVisible
                || choice.family() == PrimaryFamily::BuyReserved)) {
            purchases_[step.actor].push_back(*choice.target_card_id());
        }
        if (const auto noble = choice.noble_slot(); noble && step.noble_ids[*noble]) {
            nobles_[step.actor].push_back(*step.noble_ids[*noble]);
        }
        const bool chosen = !step.forced;
        if (chosen) ++presented_;
        std::string text = choice_text(choice, catalog_, step.noble_ids);
        if (step.refill_card) text += "; market refilled with card #" + std::to_string(*step.refill_card);
        steps_.push_back(Json(Json::Object{
            {"index", Json(static_cast<std::uint64_t>(steps_.size() + 1))},
            {"game_ply", Json(step.game_ply)},
            {"actor", Json(step.actor)},
            {"phase", Json(decision_phase_name(choice.phase()))},
            {"action_key", Json(choice_key(choice))},
            {"forced", Json(step.forced)},
            {"choice", Json::parse(choice_json(choice, step.noble_ids))},
            {"refill_slot", step.refill_slot ? Json(*step.refill_slot) : Json()},
            {"refill_card", step.refill_card ? Json(*step.refill_card) : Json()},
            {"text", Json(std::move(text))},
            {"elapsed_ms", chosen ? Json(referee_->elapsed_ms(presented_ - 1)) : Json()},
            {"overtime", Json(chosen && referee_->overtime(presented_ - 1))},
            {"search", chosen ? reports_[presented_ - 1].search : Json()},
            {"ponder", chosen ? reports_[presented_ - 1].ponder : Json()},
            {"history_index", Json(static_cast<std::uint64_t>(presented_))},
        }));
    }
}

// Views

bool Match::analysis_visible() const noexcept {
    return settings_.show_analysis || status_ == MatchStatus::Finished;
}

// Hide reports based on another seat's private cards until finish.
Json Match::visible_report(const Json& report, const std::uint8_t perspective) const {
    if (!analysis_visible()) return Json();
    // Player exports can already lack a report's actor.
    const Json* actor = report.is_null() ? nullptr : report.find("actor");
    if (!actor || status_ == MatchStatus::Finished || !report.at("concealed").as_bool("concealed")
        || actor->as_uint("actor", 8) == perspective) {
        return report;
    }
    return Json(Json::Object{{"kind", report.at("kind")}, {"seat", report.at("seat")}, {"concealed", true}});
}

// Stream immutable steps; redact without copying reports.
void Match::append_steps(std::string& out, const std::optional<std::uint8_t> perspective) const {
    out += '[';
    for (const Json& step : steps_) {
        if (&step != &steps_.front()) out += ',';
        if (!perspective || status_ == MatchStatus::Finished) {
            step.dump_to(out);
            continue;
        }
        out += '{';
        for (const auto& [name, value] : step.as_object("step")) {
            if (out.back() != '{') out += ',';
            append_quoted(out, name);
            out += ':';
            if (name == "search" || name == "ponder") visible_report(value, *perspective).dump_to(out);
            else value.dump_to(out);
        }
        out += '}';
    }
    out += ']';
}

Json Match::settings_value() const {
    return Json(Json::Object{
        {"game_id", Json(game_id_)},
        {"started_at", Json(started_at_)},
        {"seed", Json(std::to_string(settings_.seed))},
        {"setup_seed", Json(std::to_string(episode().setup_seed()))},
        {"episode_seed", Json(std::to_string(episode().episode_seed()))},
        {"time_control", time_control_json(settings_.time_control)},
        {"show_analysis", Json(settings_.show_analysis)},
    });
}

Json Match::seats_value() const {
    Json seats = Json::array();
    for (std::uint8_t index = 0; index < settings_.seats.size(); ++index) {
        const Seat& seat = settings_.seats[index];
        seats.push(Json(Json::Object{
            {"seat", Json(index)},
            {"kind", Json(kind_name(seat.kind))},
            {"name", Json(seat.name)},
            {"identity", Json(seat.identity)},
            {"actor", seat.actor},
            {"ponder", Json(seat.ponder)},
        }));
    }
    return seats;
}

Json Match::clock_value(const double now_ms) const {
    const GameClock& clock = this->clock();
    Json remaining = Json::array();
    for (std::uint8_t seat = 0; seat < settings_.seats.size(); ++seat) {
        remaining.push(Json(clock.remaining_ms(seat, now_ms)));
    }
    const std::optional<std::uint8_t> actor = clock.actor();
    return Json(Json::Object{
        {"actor", actor ? Json(*actor) : Json()},
        {"running", Json(clock.running())},
        {"remaining_ms", std::move(remaining)},
    });
}

Json Match::thinking_value(const std::uint8_t perspective, const double now_ms) const {
    return Json(Json::Object{
        {"active", Json(thinking_since_.has_value())},
        {"seat", job_ ? Json(job_->seat) : Json()},
        {"kind", job_ ? Json(job_name(job_->kind)) : Json()},
        {"elapsed_ms", thinking_since_ ? Json(static_cast<std::int64_t>(std::llround(now_ms - *thinking_since_)))
                                       : Json()},
        {"live", visible_report(live_, perspective)},
        {"review", visible_report(review_, perspective)},
        {"grading", analyst_.empty() ? Json() : Json(Json::Object{
            {"actor", Json(analyst_)},
            {"done", Json(static_cast<std::uint64_t>(grades_.size()))},
            {"total", Json(static_cast<std::uint64_t>(episode().decided()))},
            {"running", Json(job_ && job_->kind == JobKind::Grade)},
        })},
    });
}

const std::string& Match::snapshot_json(const std::uint8_t perspective, const std::size_t position) {
    std::vector<std::string>& rendered = rendered_[perspective];
    while (rendered.size() <= position) {
        const Snapshot& snapshot = history_[rendered.size()];
        // Snapshot counters bound acquisition prefixes, including late first reads.
        const auto seats = [&](const auto& lists, const auto count) {
            Json out = Json::array();
            for (std::size_t seat = 0; seat < lists.size(); ++seat) {
                Json ids = Json::array();
                const auto length = snapshot.world.state.players[seat].*count;
                for (std::size_t i = 0; i < length; ++i) ids.push(Json(lists[seat][i]));
                out.push(std::move(ids));
            }
            return out;
        };
        std::string out = "{";
        raw_member(out, "board", board_json(observe(snapshot.world, perspective), catalog_, snapshot.terminal));
        member(out, "nobles", seats(nobles_, &PlayerState::noble_count));
        member(out, "purchases", seats(purchases_, &PlayerState::purchased_cards));
        rendered.push_back(out + '}');
    }
    return rendered[position];
}

std::string Match::grades(const std::uint8_t perspective, const std::size_t since) const {
    if (perspective >= settings_.seats.size()) reject("no such seat");
    Json::Array shown;
    for (std::size_t index = since; index < grades_.size(); ++index) {
        shown.push_back(visible_report(grades_[index], perspective));
    }
    return Json(Json::Object{
        {"total", Json(static_cast<std::uint64_t>(episode().decided()))},
        {"grades", Json(std::move(shown))},
    }).dump();
}

std::string Match::state(
    const std::uint8_t perspective, const std::optional<std::uint64_t> since, const double now_ms) {
    if (perspective >= settings_.seats.size()) reject("no such seat");
    expire(now_ms);
    std::string out = "{";
    member(out, "version", Json(version_));
    member(out, "clock", clock_value(now_ms));
    member(out, "thinking", thinking_value(perspective, now_ms));
    if (since && *since == version_) return out + '}';
    const std::uint8_t actor = episode().current_player();
    const bool to_move = status_ == MatchStatus::Running && !episode().is_terminal() && actor == perspective
        && settings_.seats[actor].kind == SeatKind::Human;
    member(out, "revision", Json(revision()));
    member(out, "status", Json(status_name(status_)));
    member(out, "error", error_.empty() ? Json() : Json(error_));
    member(out, "perspective", Json(perspective));
    member(out, "settings", settings_value());
    member(out, "seats", seats_value());
    member(out, "conditions", game().conditions);
    member(out, "max_game_plies", Json(game().max_game_plies));
    raw_member(out, "board", board_json(episode().view(perspective), catalog_, episode().terminal()));
    raw_member(out, "choices", to_move ? choices_json(episode().legal_choices(), episode().world().state)
                                   : std::string("[]"));
    raw_member(out, "takes", to_move ? token_takes_json(episode().world()) : std::string("[]"));
    member(out, "last_search", visible_report(last_search_, perspective));
    out += R"(,"log":)";
    append_steps(out, perspective);
    std::string history = "[";
    for (std::size_t position = 0; position < history_.size(); ++position) {
        if (position) history += ',';
        history += snapshot_json(perspective, position);
    }
    raw_member(out, "history", history + ']');
    member(out, "pauses", Json(pauses_));
    member(out, "result", result_value());
    return out + '}';
}

Json Match::result_value() const {
    return referee_->result() ? match_result_json(*referee_->result()) : Json();
}

// The referee's record proves the game; the host adds seats, settings and reports.
std::string Match::log_value(const std::optional<std::uint8_t> perspective, const double now_ms) const {
    Json::Array reports;
    reports.reserve(reports_.size());
    const auto shown = [&](const Json& report) {
        return !perspective || status_ == MatchStatus::Finished ? report : visible_report(report, *perspective);
    };
    for (const Reports& entry : reports_) {
        reports.push_back(Json(Json::Object{{"search", shown(entry.search)}, {"ponder", shown(entry.ponder)}}));
    }
    return Json(Json::Object{
        {"log_contract", Json(host_.log_contract)},
        {"log_schema", Json(kMatchLogSchema)},
        {"game_id", Json(game_id_)},
        {"started_at", Json(started_at_)},
        {"seed", Json(std::to_string(settings_.seed))},
        {"show_analysis", Json(settings_.show_analysis)},
        {"seats", seats_value()},
        {"conditions", game().conditions},
        {"pauses", Json(pauses_)},
        {"record", referee_->record(now_ms)},
        {"reports", Json(std::move(reports))},
    }).dump();
}

std::string Match::export_log(const std::uint8_t perspective, const double now_ms) {
    if (perspective >= settings_.seats.size()) reject("no such seat");
    return log_value(perspective, now_ms);
}

std::string Match::archive_log(const double now_ms) { return log_value(std::nullopt, now_ms); }

std::string Match::export_text(const std::uint8_t perspective, const double) {
    if (perspective >= settings_.seats.size()) reject("no such seat");
    std::vector<std::string> names;
    for (const Seat& seat : settings_.seats) names.push_back(seat.name);
    std::string title;
    for (std::size_t seat = 0; seat < names.size(); ++seat) title += (seat ? " vs " : "") + names[seat];
    std::string out = "Splendor: " + title + "\n";
    out += "seed " + std::to_string(settings_.seed) + " (setup " + std::to_string(episode().setup_seed())
        + ", episode " + std::to_string(episode().episode_seed()) + "); " + time_control_text(settings_.time_control)
        + "; analysis shown during play: " + (settings_.show_analysis ? "yes" : "no") + "; pauses "
        + std::to_string(pauses_) + "\n";
    for (const Json& step : steps_) {
        const Json& choice = step.at("choice");
        const bool forced = step.at("forced").as_bool("forced");
        if (forced && choice.at("phase").as_string("phase") == "cleanup") {
            const auto& returned = choice.at("returned").as_array("returned");
            const bool any = std::any_of(returned.begin(), returned.end(),
                [](const Json& count) { return count.as_uint("count") != 0; });
            if (!any && choice.at("noble").is_null()) continue;
        }
        std::string note = forced ? " (forced)" : "";
        if (step.at("overtime").as_bool("overtime")) note += " (over time)";
        out += "Turn " + std::to_string(step.at("game_ply").as_uint("game_ply") + 1) + ' '
            + names[step.at("actor").as_uint("actor")] + ": " + step.at("text").as_string("text") + note + "\n";
    }
    if (const std::optional<MatchResult>& result = referee_->result()) {
        const auto places = match_placements(*result);
        std::string first_placed;
        std::size_t first = 0;
        for (std::size_t seat = 0; seat < names.size(); ++seat) {
            if (places[seat] == 1) first_placed += (first++ ? " and " : "") + names[seat];
        }
        // Every seat sharing first place is a draw, as at the ply cap.
        std::string outcome = first == names.size() ? std::string("Draw")
                                                    : first_placed + (first == 1 ? " wins" : " share first place");
        for (const Elimination& elimination : referee_->eliminations()) {
            outcome += "; " + names[elimination.seat] + " eliminated ("
                + std::string(elimination_cause_name(elimination.cause)) + ")";
        }
        std::string prestige;
        for (std::size_t seat = 0; seat < names.size(); ++seat) {
            prestige += (seat ? "-" : "") + std::to_string(result->final_prestige[seat]);
        }
        out += "Result: " + outcome + " (" + std::string(match_termination_name(result->reason)) + ", prestige "
            + prestige + ")\n";
    }
    return out;
}

// Archive

Json log_summary(const Json& log, const std::string_view log_contract) {
    if (log.at("log_contract").as_string("log_contract") != log_contract) {
        reject("not a " + std::string(log_contract) + " log");
    }
    const Json& record = log.at("record");
    const Json& result = record.at("result");
    // Validate before aggregation so errors identify the archive file.
    const Json::Array& logged_seats = log.at("seats").as_array("seats");
    if (logged_seats.size() < kMinPlayers || logged_seats.size() > kMaxPlayers) reject("player count is unsupported");
    if (!result.is_null()) {
        const Json::Array& places = result.at("placements").as_array("placements");
        if (places.size() != logged_seats.size()) reject("a result places every seat");
        for (const Json& place : places) {
            const std::uint64_t value = place.as_uint("placement", 3);
            if (value == 0 || value > places.size()) reject("placements run from one to the seat count");
        }
    }
    bool human = false;
    bool agent = false;
    Json seats = Json::array();
    for (const Json& seat : logged_seats) {
        const std::string& kind = seat.at("kind").as_string("kind");
        seat.at("seat").as_uint("seat", 3);
        if (kind == "agent") seat.at("identity").as_string("identity");
        human = human || kind == "human";
        agent = agent || kind == "agent";
        seats.push(Json(Json::Object{
            {"seat", seat.at("seat")}, {"kind", Json(kind)}, {"name", seat.at("name")},
            {"identity", seat.at("identity")}, {"actor", seat.at("actor")}}));
    }
    const std::uint64_t decisions = record.at("decisions").as_array("decisions").size();
    const bool show_analysis = log.at("show_analysis").as_bool("show_analysis");
    const bool ordinary = !result.is_null() && human && agent && !show_analysis
        && record.at("eliminations").as_array("eliminations").empty();
    return Json(Json::Object{
        {"game_id", log.at("game_id")},
        {"started_at", log.at("started_at")},
        {"seats", std::move(seats)},
        {"time_control", record.at("time_control")},
        {"show_analysis", Json(show_analysis)},
        {"decisions", Json(decisions)},
        {"result", result},
        {"ordinary", Json(ordinary)},
    });
}

Json archive_records(const Json::Array& summaries) {
    Json records = Json::array();
    const auto record_of = [&records](const Json& seat) -> Json& {
        const std::string& identity = seat.at("identity").as_string("identity");
        for (Json& record : records.as_array("records")) {
            if (record.at("identity").as_string("identity") == identity) return record;
        }
        records.push(Json(Json::Object{
            {"identity", Json(identity)}, {"name", seat.at("name")}, {"actor", seat.at("actor")},
            {"human_wins", Json(0)}, {"agent_wins", Json(0)}, {"draws", Json(0)},
            {"other_finished", Json(0)}, {"unfinished", Json(0)}}));
        return records.as_array("records").back();
    };
    const auto bump = [](Json& record, const std::string_view field) {
        record.set(field, Json(record.at(field).as_uint(field) + 1));
    };
    for (const Json& summary : summaries) {
        const Json::Array& seats = summary.at("seats").as_array("seats");
        const bool has_human = std::any_of(seats.begin(), seats.end(),
            [](const Json& seat) { return seat.at("kind").as_string("kind") == "human"; });
        if (!has_human) continue;
        const Json& result = summary.at("result");
        SeatMask winners = 0;
        SeatMask humans = 0;
        if (!result.is_null()) {
            const Json::Array& places = result.at("placements").as_array("placements");
            for (std::size_t seat = 0; seat < places.size(); ++seat) {
                if (places[seat].as_uint("placement", 3) == 1) winners = static_cast<SeatMask>(winners | (1U << seat));
            }
        }
        for (const Json& seat : seats) {
            if (seat.at("kind").as_string("kind") == "human") {
                humans = static_cast<SeatMask>(humans | (1U << seat.at("seat").as_uint("seat", 3)));
            }
        }
        // Count repeated identities once; first place counts as a win unless a human shares it.
        std::vector<std::pair<const Json*, SeatMask>> identities;
        for (const Json& seat : seats) {
            if (seat.at("kind").as_string("kind") != "agent") continue;
            const auto bit = static_cast<SeatMask>(1U << seat.at("seat").as_uint("seat", 3));
            const std::string& identity = seat.at("identity").as_string("identity");
            const auto known = std::find_if(identities.begin(), identities.end(), [&identity](const auto& entry) {
                return entry.first->at("identity").as_string("identity") == identity;
            });
            if (known == identities.end()) {
                identities.emplace_back(&seat, bit);
            } else {
                known->second = static_cast<SeatMask>(known->second | bit);
            }
        }
        for (const auto& [first, own] : identities) {
            Json& record = record_of(*first);
            if (result.is_null()) {
                bump(record, "unfinished");
            } else if (!summary.at("ordinary").as_bool("ordinary")) {
                bump(record, "other_finished");
            } else if ((winners & own) != 0 && (winners & humans) == 0) {
                bump(record, "agent_wins");
            } else if ((winners & own) == 0 && (winners & humans) != 0) {
                bump(record, "human_wins");
            } else {
                bump(record, "draws");
            }
        }
    }
    return records;
}

}  // namespace splendor::play
