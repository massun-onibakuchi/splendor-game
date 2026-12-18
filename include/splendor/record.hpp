#pragma once

#include "splendor/episode.hpp"
#include "splendor/json.hpp"

#include <memory>
#include <optional>
#include <string_view>

// A game as the facts that reproduce it: contracts, catalog digest, ply cap, seeds and every
// exposed decision's key, with its result once decided (docs/specs/game-engine.md#records).
namespace splendor {

inline constexpr std::string_view kGameRecordContract = "splendor-game-record-v1";

// `timed_out` records the pending actor's loss on time.
Json game_record(const TurnEpisode& episode, bool timed_out = false);

struct ReplayedRecord {
    std::unique_ptr<TurnEpisode> episode;
    std::optional<MatchResult> result;
};

// Accepts only this build's contracts and `catalog`, keys legal in order, and the replayed result
// or a timeout of the pending actor.
ReplayedRecord replay_record(const Json& record, const Catalog& catalog);

}  // namespace splendor
