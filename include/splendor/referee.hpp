#pragma once

#include "splendor/clock.hpp"
#include "splendor/episode.hpp"
#include "splendor/json.hpp"
#include "splendor/match.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string_view>
#include <vector>

// One refereed game between participants that decide elsewhere (docs/specs/arena.md): decisions by
// number, Fischer time adjudicated before any key, eliminations as match facts, and the record that
// replays it all. What an elimination means for further play is the arena's call.
namespace splendor {

inline constexpr std::string_view kGameRecordContract = "splendor-game-record-v1";

// Drawn by the referee per game. The seeds fix every draw: publish them only in finished records.
struct GameSetup {
    std::uint8_t player_count{};
    std::uint32_t max_game_plies{};
    std::uint64_t setup_seed{};
    std::uint64_t episode_seed{};
    bool operator==(const GameSetup&) const = default;
};

enum class EliminationCause : std::uint8_t { Timeout, Forfeit };
std::string_view elimination_cause_name(EliminationCause cause);

// A seat eliminated while decision `decision` was pending. A timed game's pending actor records the
// time it had spent on that decision.
struct Elimination {
    std::uint8_t seat{};
    EliminationCause cause{};
    std::size_t decision{};
    std::optional<std::int64_t> elapsed_ms;
    bool operator==(const Elimination&) const = default;
};

// Why a submission was refused; a refused submission changes nothing.
enum class Refusal : std::uint8_t { Finished, Stopped, TimedOut, StaleDecision, NotActor, IllegalKey };
std::string_view refusal_name(Refusal refusal);

class Referee {
public:
    // Untimed without a time control. Starts stopped.
    Referee(const Catalog& catalog, const GameSetup& setup, std::optional<TimeControl> time_control);
    Referee(Catalog&&, const GameSetup&, std::optional<TimeControl>) = delete;
    Referee(const Referee&) = delete;
    Referee& operator=(const Referee&) = delete;
    // Replays a record, verifying every fact; stopped at its pending decision, or finished.
    static std::unique_ptr<Referee> restore(const Catalog& catalog, const Json& record);
    static std::unique_ptr<Referee> restore(Catalog&&, const Json&) = delete;

    // Positions, legal choices and history; its world() and seeds are the referee's alone.
    const TurnEpisode& episode() const noexcept { return episode_; }
    // Absent for an untimed game.
    const std::optional<GameClock>& clock() const noexcept { return clock_; }
    // The pending decision's number: the decisions made so far.
    std::size_t decision() const noexcept { return episode_.decided(); }
    bool running() const noexcept { return running_; }
    bool finished() const noexcept { return result_.has_value(); }
    const std::optional<MatchResult>& result() const noexcept { return result_; }
    // In elimination order.
    const std::vector<Elimination>& eliminations() const noexcept { return eliminations_; }
    bool eliminated(std::uint8_t seat) const;
    // A made decision's charged time, and whether it came after its seat's time ran out.
    std::int64_t elapsed_ms(std::size_t decision) const;
    bool overtime(std::size_t decision) const;

    // Starts or resumes the pending decision's clock; submissions are accepted while running.
    void run(double now_ms);
    void stop(double now_ms);
    // Eliminates the pending actor, if still in play, once its time has run out under
    // TimeoutRule::Eliminate. The game goes on: eliminated seats still decide through submissions.
    bool adjudicate(double now_ms);
    // Steps since the last drain, forced ones included: what hosts present between decisions.
    void drain_trace(std::vector<TurnTraceStep>& out) { episode_.drain_trace(out); }
    // Applies `key` for `seat` at decision number `decision` once time is adjudicated.
    std::optional<Refusal> submit(std::uint8_t seat, std::size_t decision, std::string_view key, double now_ms);
    std::optional<Refusal> submit_index(
        std::uint8_t seat, std::size_t decision, std::size_t choice, double now_ms);
    // Eliminates a seat still in play at the arena's call; false once the seat is out or the game over.
    bool forfeit(std::uint8_t seat, double now_ms);
    // Ends the game before a terminal position, on its standings once time is adjudicated.
    void end(double now_ms);

    // The `splendor-game-record-v1` record. A running clock needs `now_ms`.
    Json record(std::optional<double> now_ms = std::nullopt) const;

private:
    std::optional<Refusal> admit(std::uint8_t seat, std::size_t decision, double now_ms);
    void decide(std::size_t choice, double now_ms);
    void eliminate(std::uint8_t seat, EliminationCause cause, double now_ms);
    void finish(MatchTermination reason, double now_ms);
    void replay(const Json& record);

    TurnEpisode episode_;
    std::optional<GameClock> clock_;
    bool running_{};
    std::optional<MatchResult> result_;
    std::vector<Elimination> eliminations_;
    // Turn use when the pending decision opened: a CLEANUP's MAIN time.
    std::int64_t decision_start_ms_{};
    std::vector<std::int64_t> elapsed_;
    std::vector<bool> overtime_;
};

}  // namespace splendor
