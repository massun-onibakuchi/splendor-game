#pragma once

#include "splendor/json.hpp"
#include "splendor/referee.hpp"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Native match host (docs/specs/play.md). Callers serialize every call.
// Hosts supply time, execute jobs and persist logs.
namespace splendor::play {

// Composers name persisted logs with MatchHost::log_contract.
inline constexpr std::string_view kMatchLogSchema = "splendor-match-log-v2";
inline constexpr std::string_view kSetupSeedDomain = "match-setup";
inline constexpr std::string_view kEpisodeSeedDomain = "match-episode";

enum class SeatKind : std::uint8_t { Human, Agent };

// Archive identity is stable across names and paths.
struct Actor {
    std::string name;
    std::string identity;
    Json summary;
    std::vector<std::uint8_t> player_counts;
};

// `conditions` are logged verbatim.
struct GameRules {
    std::uint32_t max_game_plies{};
    Json conditions;
};

struct MatchHost {
    std::string log_contract;
    std::map<std::uint8_t, GameRules> games;
    std::vector<Actor> actors;

    // Throws for a seat count the host does not offer.
    const GameRules& game(std::size_t seats) const;
};

// Host JSON: log_contract, games by seat count, actors.
MatchHost parse_host(const Json& description);

struct Seat {
    SeatKind kind{};
    std::string name;
    std::string identity;
    Json actor;
    bool ponder{};
};

// Request JSON: seats, time_control (the referee's), show_analysis, seed. Seat 0 starts.
struct MatchSettings {
    std::vector<Seat> seats;
    std::uint64_t seed{};
    TimeControl time_control;
    bool show_analysis{};
};

MatchSettings parse_settings(const Json& request, const MatchHost& host);

enum class MatchStatus : std::uint8_t { Ready, Running, Paused, Finished };
enum class JobKind : std::uint8_t { Move, Ponder, Review, Grade };

std::string_view kind_name(SeatKind kind);
std::string_view job_name(JobKind kind);

// Move, ponder, review or grade. `concealed` marks a report based on private cards.
struct Job {
    std::uint64_t id{};
    JobKind kind{};
    std::uint8_t seat{};
    std::uint8_t root_actor{};
    std::uint64_t revision{};
    std::optional<std::size_t> position;
    bool concealed{};
    // The action key a grade judges.
    std::string played{};
    bool operator==(const Job&) const = default;
};

class Match {
public:
    // Wall time names the game and UTC start.
    Match(const Catalog& catalog, MatchHost host, MatchSettings settings, std::uint64_t unix_ms);
    // Verify the record before adopting reports. Unfinished games restart paused.
    static std::unique_ptr<Match> restore(const Catalog& catalog, MatchHost host, const Json& log);
    Match(const Match&) = delete;
    Match& operator=(const Match&) = delete;

    // `now_ms` is monotonic. A seat that runs out of time is eliminated and the game ends.
    void start(double now_ms);
    void pause(double now_ms);
    void resume(double now_ms);
    // Adjudicate time before stopping.
    void close(double now_ms);
    void play(std::string_view action_key, std::uint64_t revision, double now_ms);
    // Null stops review analysis.
    void analyze(std::optional<std::size_t> position);
    // Grade every decision made so far, in order, with one offered actor that need not be seated.
    // Paused or finished matches only; grading before the finish turns the match's analysis on.
    // Resuming play suspends grading, and grading again continues it. Another actor starts over.
    void grade(std::string_view actor);
    void stop_grading();

    // Shared episode survives replacement of the review job.
    const std::optional<Job>& job() const noexcept { return job_; }
    std::shared_ptr<const TurnEpisode> job_episode() const;
    void publish(std::uint64_t job, std::string_view report, std::uint64_t simulations);
    void finish(std::uint64_t job, double now_ms);
    // Index into the job's decision.
    void play_agent(
        std::uint64_t job, std::size_t choice, std::optional<std::string_view> report, double now_ms);
    void fail(std::uint64_t job, std::string_view error, double now_ms);

    // Matching `since` returns only clock and thinking updates.
    std::string state(std::uint8_t perspective, std::optional<std::uint64_t> since, double now_ms);
    // `{total, grades}`: the grades from `since` on, by decision, concealed like other reports.
    std::string grades(std::uint8_t perspective, std::size_t since) const;
    std::string export_log(std::uint8_t perspective, double now_ms);
    std::string export_text(std::uint8_t perspective, double now_ms);
    // Unredacted archive log.
    std::string archive_log(double now_ms);
    // Acknowledge with take_unsaved() only after persisting.
    bool unsaved() const noexcept { return unsaved_; }
    // Never-started matches have no log.
    bool take_unsaved() noexcept;

    const TurnEpisode& episode() const noexcept { return referee_->episode(); }
    const GameClock& clock() const noexcept { return *referee_->clock(); }
    const std::vector<Seat>& seats() const noexcept { return settings_.seats; }
    MatchStatus status() const noexcept { return status_; }
    std::uint64_t version() const noexcept { return version_; }
    const std::string& game_id() const noexcept { return game_id_; }
    std::uint8_t default_perspective() const noexcept;

private:
    struct Snapshot {
        Decision world;
        std::optional<TerminalFacts> terminal;
    };
    // A decision's agent reports: the deciding search and a ponder beside a human move.
    struct Reports {
        Json search;
        Json ponder;
    };

    Match(const Catalog& catalog, MatchHost host, MatchSettings settings, std::string game_id,
          std::string started_at, std::shared_ptr<Referee> referee);

    std::uint64_t revision() const noexcept { return history_.size() - 1; }
    const GameRules& game() const { return host_.game(settings_.seats.size()); }
    bool analysis_visible() const noexcept;
    bool concealed_actor(const State& state, std::uint8_t seat) const;
    Json visible_report(const Json& report, std::uint8_t perspective) const;
    void append_steps(std::string& out, std::optional<std::uint8_t> perspective) const;
    std::string log_value(std::optional<std::uint8_t> perspective, double now_ms) const;
    Json result_value() const;
    Json settings_value() const;
    Json seats_value() const;
    Json clock_value(double now_ms) const;
    Json thinking_value(std::uint8_t perspective, double now_ms) const;
    const std::string& snapshot_json(std::uint8_t perspective, std::size_t position);

    void touch();
    void expire(double now_ms);
    bool current_job(std::uint64_t id, double now_ms);
    void halt();
    void advance(double now_ms);
    void grade_next();
    // A fresh episode at a past position; live play is never rewound.
    std::shared_ptr<TurnEpisode> replayed(std::size_t position) const;
    void launch(JobKind kind, std::uint8_t seat, double now_ms, std::optional<std::size_t> position = {});
    // Present the referee's newest decision with its reports.
    void decided(Json search, Json ponder);
    // Turn newly traced steps into presentation steps.
    void present();

    const Catalog& catalog_;
    MatchHost host_;
    MatchSettings settings_;
    std::string game_id_;
    std::string started_at_;
    std::shared_ptr<Referee> referee_;
    std::vector<TurnTraceStep> trace_;
    MatchStatus status_{MatchStatus::Ready};
    std::string error_;
    std::uint64_t version_{};
    std::uint64_t pauses_{};
    bool unsaved_{};
    Json::Array steps_;
    // Decisions presented so far, and each decision's reports.
    std::size_t presented_{};
    std::vector<Reports> reports_;
    std::vector<Snapshot> history_;
    std::vector<std::vector<std::uint16_t>> nobles_;
    std::vector<std::vector<std::uint16_t>> purchases_;
    // Immutable history cache by perspective and position.
    std::vector<std::vector<std::string>> rendered_;
    std::optional<Job> job_;
    std::uint64_t next_job_{1};
    std::optional<double> thinking_since_;
    // Move simulations include paused segments and prior pondering.
    std::vector<std::uint64_t> move_work_;
    std::vector<std::uint64_t> ponder_work_;
    std::uint64_t review_work_{};
    Json live_;
    Json last_search_;
    Json review_;
    // The past position under review or grading.
    std::shared_ptr<TurnEpisode> replay_;
    std::string analyst_;
    Json grade_;
    Json::Array grades_;
};

// Rejects foreign contracts. Ordinary: finished human/agent, unassisted and without eliminations.
Json log_summary(const Json& log, std::string_view log_contract);
// Aggregate ordinary human results by agent identity.
Json archive_records(const Json::Array& summaries);

}  // namespace splendor::play
