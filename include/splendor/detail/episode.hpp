#pragma once

#include "splendor/turn.hpp"

#include <array>
#include <vector>

namespace splendor::detail {

// Shared seed derivation for episode drivers.
class EpisodeSeeds {
public:
    EpisodeSeeds() = default;
    explicit EpisodeSeeds(std::uint64_t episode_seed);

    std::uint64_t episode() const noexcept { return episode_; }
    // Agent seed shared by MAIN and CLEANUP.
    std::uint64_t decision(const State& state) const;
    // Separates CLEANUP randomness from MAIN.
    std::uint64_t decision(const Decision& decision) const;
    // Private environment draw seed; never passed to agents.
    std::uint64_t draw(const State& state) const;

private:
    std::uint64_t episode_{};
    std::array<std::uint64_t, kMaxPlayers> policy_{};
};

// Uniform over ascending outcome_card_ids.
std::uint16_t select_episode_chance_card(
    const CardSet& card_ids,
    std::uint64_t draw_seed);

struct PlayedChoice {
    std::optional<OwedDraw> draw;
    std::optional<std::uint16_t> drawn_card;
    std::optional<TurnChoice> forced_cleanup;
};

// Applies a legal choice, resolves chance and forced cleanup, and returns terminal facts if any.
std::optional<TerminalFacts> play_choice(
    Decision& decision,
    const TurnChoice& selected,
    const EpisodeSeeds& seeds,
    std::uint32_t max_game_plies,
    const Catalog& catalog,
    PlayedChoice* played = nullptr);

// Consume singleton decisions until policy is needed or play ends.
std::optional<TerminalFacts> play_forced(
    Decision& decision,
    std::vector<TurnChoice>& choices,
    const EpisodeSeeds& seeds,
    std::uint32_t max_game_plies,
    const Catalog& catalog);

}  // namespace splendor::detail
