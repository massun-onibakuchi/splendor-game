#pragma once

#include "splendor/action_tree.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>

namespace splendor::detail {

// Decision-local interning. Gains and purchases can recur non-contiguously in
// key order. A card occupies exactly one source and a gain has five ternary
// digits (gold is never taken). Zero means unseen, entries store index + 1.
class ActionIntents {
public:
    explicit ActionIntents(const std::size_t choices) {
        if (choices > std::numeric_limits<std::uint16_t>::max()) {
            throw std::logic_error("a decision has more choices than intent indices");
        }
    }

    ActionNode next(const TurnChoice choice) {
        if (choice.is_cleanup()) return {ActionFamily::Cleanup, next_++, false};
        switch (choice.family()) {
            case PrimaryFamily::Take: {
                unsigned gain = 0;
                for (std::size_t c = 0; c < kGemColorCount; ++c) {
                    gain = 3 * gain + std::max<int>(0, choice.token_delta(c));
                }
                return {ActionFamily::Take, intern(gains_[gain]), choice.is_null_take()};
            }
            case PrimaryFamily::BuyVisible:
            case PrimaryFamily::BuyReserved:
                return {ActionFamily::Buy, intern(cards_[*choice.target_card_id()]), false};
            case PrimaryFamily::ReserveVisible:
            case PrimaryFamily::ReserveBlind: return {ActionFamily::Reserve, next_++, false};
            case PrimaryFamily::PassForced: return {ActionFamily::Pass, next_++, false};
        }
        throw std::logic_error("unknown primary family");
    }

private:
    std::uint16_t intern(std::uint16_t& entry) {
        if (!entry) entry = ++next_;
        return entry - 1;
    }

    static_assert(kGemColorCount == 5);
    std::array<std::uint16_t, 3 * 3 * 3 * 3 * 3> gains_{};
    std::array<std::uint16_t, kCardCount> cards_{};
    std::uint16_t next_{};
};

}  // namespace splendor::detail
