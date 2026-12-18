#pragma once

#include "splendor/match.hpp"
#include "splendor/turn.hpp"
#include "splendor/detail/episode.hpp"

#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace splendor {

// Typed pre-choice trace; noble IDs resolve slots. Never records private draw identities.
struct TurnTraceStep {
    TurnChoice choice;
    std::uint32_t game_ply{};
    std::uint8_t actor{};
    bool forced{};
    std::array<OptionalCardId, kMaxVisibleNobles> noble_ids{};
    // Public refill only; ending turns skip it.
    OptionalSeatId refill_slot;
    OptionalCardId refill_card;
    OptionalSeatId blind_draw_tier;
    bool operator==(const TurnTraceStep&) const = default;
};
static_assert(sizeof(TurnTraceStep) == 24);

// Catalog outlives the episode. Views/references expire on selection; never give agents world().
// History replays packed choices via a cached cursor, without recording state copies.
class TurnEpisode {
public:
    TurnEpisode(
        const Catalog& catalog,
        std::uint8_t player_count,
        std::uint32_t max_game_plies,
        std::uint64_t setup_seed,
        std::uint64_t episode_seed);
    TurnEpisode(Catalog&&, std::uint8_t, std::uint32_t, std::uint64_t, std::uint64_t) = delete;
    TurnEpisode(const TurnEpisode&) = delete;
    TurnEpisode& operator=(const TurnEpisode&) = delete;

    const Catalog& catalog() const noexcept { return catalog_; }
    std::uint32_t max_game_plies() const noexcept { return max_game_plies_; }
    // Host-only: they fix the setup and every draw, so participants learn them from a finished record.
    std::uint64_t setup_seed() const noexcept { return setup_seed_; }
    std::uint64_t episode_seed() const noexcept { return seeds_.episode(); }
    std::uint8_t player_count() const noexcept { return decision_.state.player_count; }
    const Decision& world() const noexcept { return decision_; }
    PlayerView view(std::uint8_t observer) const { return splendor::observe(decision_, observer); }
    // Key order; empty at terminal.
    const std::vector<TurnChoice>& legal_choices() const noexcept { return choices_; }
    std::uint64_t decision_seed() const;

    std::uint32_t game_ply() const noexcept { return decision_.state.game_ply; }
    std::uint8_t current_player() const noexcept { return decision_.state.current_player; }
    bool is_terminal() const noexcept { return terminal_.has_value(); }
    const std::optional<TerminalFacts>& terminal() const noexcept { return terminal_; }
    // Only a pending actor can time out.
    std::optional<MatchResult> adjudicate_timeout(const GameClock& clock, double now_ms) const;

    // Applies the choice and ensuing forced steps.
    void select(std::size_t choice_index);
    // Rejects an unknown key before mutation.
    void select(std::string_view action_key);

    // All steps since last drain, including forced ones.
    std::vector<TurnTraceStep> drain_trace();
    void drain_trace(std::vector<TurnTraceStep>& out);

    // Exposed decisions in play order, the pending one numbered `decided()`: the world
    // (host-only, like world()), as `observer` knew it, and the chosen action.
    std::size_t decided() const noexcept { return decided_choices_.size(); }
    Decision decided_world(std::size_t index) const;
    PlayerView decided_view(std::size_t index, std::uint8_t observer) const;
    const TurnChoice& decided_choice(std::size_t index) const;

private:
    struct ReplayCursor {
        Decision decision;
        std::size_t index{};
        std::vector<TurnChoice> choices;
    };

    void settle();
    void select_choice(TurnChoice choice);
    void apply(TurnChoice choice, bool forced);

    const Catalog& catalog_;
    std::uint32_t max_game_plies_;
    std::uint64_t setup_seed_;
    detail::EpisodeSeeds seeds_;
    State initial_state_;
    Decision decision_;
    std::vector<TurnChoice> choices_;
    std::optional<TerminalFacts> terminal_;
    std::vector<TurnTraceStep> trace_;
    std::vector<TurnChoice> decided_choices_;
    mutable std::optional<ReplayCursor> replay_;
};

}  // namespace splendor
