#pragma once

#include "splendor/episode.hpp"
#include "splendor/json.hpp"
#include "splendor/replay.hpp"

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
inline constexpr std::string_view kMatchLogSchema = "splendor-match-log-v1";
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

// Request JSON: seats, time_control, show_analysis, seed. Seat 0 starts.
struct MatchSettings {
    std::vector<Seat> seats;
    std::uint64_t seed{};
    Json time_control;
    bool show_analysis{};
};

MatchSettings parse_settings(const Json& request, const MatchHost& host);

enum class MatchStatus : std::uint8_t { Ready, Running, Paused, Finished };
enum class JobKind : std::uint8_t { Move, Ponder, Review };

std::string_view kind_name(SeatKind kind);
std::string_view job_name(JobKind kind);

// Move, ponder or review. `concealed` marks a report based on private cards.
struct Job {
    std::uint64_t id{};
    JobKind kind{};
    std::uint8_t seat{};
    std::uint8_t root_actor{};
    std::uint64_t revision{};
    std::optional<std::size_t> position;
    bool concealed{};
    bool operator==(const Job&) const = default;
};

class Match {
public:
    // Wall time names the game and UTC start.
    Match(const Catalog& catalog, MatchHost host, MatchSettings settings, std::uint64_t unix_ms);
    // Verify replay before adopting evidence. Unfinished games restart paused.
    static std::unique_ptr<Match> restore(
        const Catalog& catalog, MatchHost host, const Json& log, double now_ms);
    Match(const Match&) = delete;
    Match& operator=(const Match&) = delete;

    // `now_ms` is monotonic.
    void start(double now_ms);
    void pause(double now_ms);
    void resume(double now_ms);
    // Adjudicate expiry before stopping.
    void close(double now_ms);
    void play(std::string_view action_key, std::uint64_t revision, double now_ms);
    // Null stops review analysis.
    void analyze(std::optional<std::size_t> position);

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
    std::string export_log(std::uint8_t perspective, double now_ms);
    std::string export_text(std::uint8_t perspective, double now_ms);
    // Unredacted archive log.
    std::string archive_log(double now_ms);
    // Acknowledge with take_unsaved() only after persisting.
    bool unsaved() const noexcept { return unsaved_; }
    // Never-started matches have no log.
    bool take_unsaved() noexcept;

    const TurnEpisode& episode() const noexcept { return *episode_; }
    const GameClock& clock() const noexcept { return clock_; }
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

    Match(const Catalog& catalog, MatchHost host, MatchSettings settings, std::string game_id,
          std::string started_at);

    std::uint64_t revision() const noexcept { return history_.size() - 1; }
    const GameRules& game() const { return host_.game(settings_.seats.size()); }
    bool analysis_visible() const noexcept;
    bool concealed_actor(const State& state, std::uint8_t seat) const;
    Json visible_report(const Json& report, std::uint8_t perspective) const;
    void append_steps(std::string& out, std::optional<std::uint8_t> perspective) const;
    std::string log_value(std::optional<std::uint8_t> perspective, double now_ms) const;
    Json settings_value() const;
    Json seats_value() const;
    Json clock_value(double now_ms) const;
    Json thinking_value(std::uint8_t perspective, double now_ms) const;
    const std::string& snapshot_json(std::uint8_t perspective, std::size_t position);
    std::string result_value() const;

    void touch();
    void expire(double now_ms);
    bool current_job(std::uint64_t id, double now_ms);
    void halt();
    void advance(double now_ms);
    void grant_cleanup();
    void launch(JobKind kind, std::uint8_t seat, double now_ms, std::optional<std::size_t> position = {});
    std::int64_t decided(double now_ms);
    void apply_choice(std::size_t index, std::int64_t elapsed_ms, Json search, Json ponder, bool overtime);
    void record(TraceReplay* replay, std::optional<std::int64_t> elapsed_ms = {},
                Json search = {}, Json ponder = {}, bool overtime = false);
    void replay(const Json& log, double now_ms, TraceReplay& verifier);

    const Catalog& catalog_;
    MatchHost host_;
    MatchSettings settings_;
    std::string game_id_;
    std::string started_at_;
    std::uint64_t setup_seed_{};
    std::uint64_t episode_seed_{};
    std::shared_ptr<TurnEpisode> episode_;
    std::vector<TurnTraceStep> trace_;
    GameClock clock_;
    MatchStatus status_{MatchStatus::Ready};
    Json result_;
    std::string error_;
    std::uint64_t version_{};
    std::uint64_t pauses_{};
    bool unsaved_{};
    Json::Array steps_;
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
    std::shared_ptr<TurnEpisode> review_episode_;
};

// Rejects foreign contracts. Ordinary: finished human/agent, unassisted and no timeout.
Json log_summary(const Json& log, std::string_view log_contract);
// Aggregate ordinary human results by agent identity.
Json archive_records(const Json::Array& summaries);

}  // namespace splendor::play
