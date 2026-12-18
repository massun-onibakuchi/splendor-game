#pragma once

#include "splendor/episode.hpp"

#include <optional>
#include <span>
#include <string>
#include <vector>

namespace splendor {

// Replay identity binds ply, actor, key, force and public refill, not presentation.
struct RecordedStep {
    std::uint32_t game_ply{};
    std::uint8_t actor{};
    bool forced{};
    std::string action_key;
    std::optional<std::uint8_t> refill_slot;
    std::optional<std::uint16_t> refill_card;
};

class TraceReplay {
public:
    explicit TraceReplay(std::vector<RecordedStep> expected);
    void verify(std::span<const TurnTraceStep> actual);
    void finish() const;

private:
    std::vector<RecordedStep> expected_;
    std::size_t position_{};
};

}  // namespace splendor
