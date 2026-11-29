#pragma once

#include "splendor/detail/turn.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <stdexcept>

// The take family of a MAIN decision as a selection of a static, key-ordered universe.
//
// A take is its gain/give normal form `(G, R)`: `G` is a sub-multiset of an official take
// -- at most three distinct gem colours, or two of one -- and `R` a return of colours
// outside `G`, gold allowed, with `|R| = max(0, held + |G| - 10)`. Which deltas a hand of
// `held` tokens could take depends on `held` alone; whether one is legal now is a
// conjunction of per-colour tests on the bank and the hand. So each hand size owns one
// compile-time universe, sorted by choice key, with one bitset per test, and a decision
// selects its takes with a few word operations: no per-call enumeration, sort or cache.
namespace splendor::detail {
namespace take_set {

inline constexpr int kHoldLimit = 10;
// The largest gain is three tokens, so a hand of at most seven never returns any: every
// such hand shares the universe of seven.
inline constexpr int kNoReturnHeld = kHoldLimit - 3;
// The largest return: three tokens, from a hand of ten taking three.
inline constexpr std::size_t kMostReturned = kHoldLimit - kNoReturnHeld;

// Visits, in ascending choice-key order, every net delta a hand of `held` (7-10) tokens
// could take: each colour's digit runs `-1 < -2 < -3 < 0 < 1 < 2`, the byte order of its
// key field, colour by colour as the key spells them. A branch never returns more than
// the largest return; a leaf is kept when its return is exactly the overflow, and the
// empty gain only at ten.
template <typename Visit>
constexpr void visit_universe(
    const int held,
    TokenDelta& delta,
    const std::size_t color,
    const int gained,
    const bool twice,
    const int returned,
    Visit& visit) {
    if (color == kTokenColorCount) {
        if (returned == std::max(0, held + gained - kHoldLimit) && (gained != 0 || held >= kHoldLimit)) {
            visit(delta);
        }
        return;
    }
    for (int count = 1; returned + count <= held - kNoReturnHeld; ++count) {
        delta[color] = static_cast<std::int8_t>(-count);
        visit_universe(held, delta, color + 1, gained, twice, returned + count, visit);
    }
    delta[color] = 0;
    visit_universe(held, delta, color + 1, gained, twice, returned, visit);
    // Gold is never gained; a gain of two of one colour is that colour alone.
    if (color < kGemColorCount && !twice) {
        if (gained < 3) {
            delta[color] = 1;
            visit_universe(held, delta, color + 1, gained + 1, false, returned, visit);
        }
        if (gained == 0) {
            delta[color] = 2;
            visit_universe(held, delta, color + 1, 2, true, returned, visit);
        }
    }
    delta[color] = 0;
}

consteval std::size_t universe_size(const int held) {
    std::size_t size = 0;
    TokenDelta delta{};
    auto count = [&size](const TokenDelta&) { ++size; };
    visit_universe(held, delta, 0, 0, false, 0, count);
    return size;
}

inline constexpr std::uint16_t kNoEntry = 0xffff;

// The universe of a hand of `Held` tokens, in ascending choice-key order, and the entries
// each legality test removes.
template <int Held>
struct Universe {
    static constexpr std::size_t kSize = universe_size(Held);
    static constexpr std::size_t kWords = (kSize + 63) / 64;
    using Bits = std::array<std::uint64_t, kWords>;

    std::array<TokenDelta, kSize> deltas{};
    // Gains of one or two distinct colours that leave the hand below ten: legal only as
    // the official take of every available colour, when at most two are available.
    Bits partial{};
    // `G[c] >= 1`: needs colour `c` in the bank.
    std::array<Bits, kGemColorCount> gains{};
    // `G[c] == 2`: needs four of colour `c` in the bank.
    std::array<Bits, kGemColorCount> doubles{};
    // `returns[c][k]`: `R[c] > k`, illegal when the hand holds `k` of colour `c`.
    std::array<std::array<Bits, kMostReturned>, kTokenColorCount> returns{};
    // The partial entry of each gain colour set, or `kNoEntry`.
    std::array<std::uint16_t, std::size_t{1} << kGemColorCount> partial_index{};
};

template <int Held>
consteval Universe<Held> build_universe() {
    Universe<Held> universe;
    universe.partial_index.fill(kNoEntry);
    std::size_t index = 0;
    auto add = [&universe, &index](const TokenDelta& entry) {
        universe.deltas[index] = entry;
        const std::size_t word = index / 64;
        const std::uint64_t bit = std::uint64_t{1} << (index % 64);
        unsigned gain_colors = 0;
        int gained = 0;
        bool twice = false;
        for (std::size_t color = 0; color < kGemColorCount; ++color) {
            if (entry[color] <= 0) continue;
            gain_colors |= 1U << color;
            gained += entry[color];
            universe.gains[color][word] |= bit;
            if (entry[color] == 2) {
                twice = true;
                universe.doubles[color][word] |= bit;
            }
        }
        for (std::size_t color = 0; color < kTokenColorCount; ++color) {
            for (std::size_t kept = 0; kept < kMostReturned; ++kept) {
                if (-entry[color] > static_cast<int>(kept)) universe.returns[color][kept][word] |= bit;
            }
        }
        if (!twice && gained < 3 && Held + gained < kHoldLimit) {
            universe.partial[word] |= bit;
            universe.partial_index[gain_colors] = static_cast<std::uint16_t>(index);
        }
        ++index;
    };
    TokenDelta delta{};
    visit_universe(Held, delta, 0, 0, false, 0, add);
    return universe;
}

template <int Held>
inline constexpr Universe<Held> kUniverse = build_universe<Held>();

// Per gain shape `(count of gains, returns per gain)`, summed:
// seven: 10 triples, 5 doubles, 10 pairs and 5 singles, no returns;
// eight: 10 triples x 3, 5 doubles, 10 pairs, 5 singles;
// nine: 10 triples x 6, 5 doubles x 5, 10 pairs x 4, 5 singles;
// ten: 10 triples x 10, 5 doubles x 15, 10 pairs x 10, 5 singles x 5, the null move.
static_assert(Universe<7>::kSize == 30);
static_assert(Universe<8>::kSize == 50);
static_assert(Universe<9>::kSize == 130);
static_assert(Universe<10>::kSize == 301);
inline constexpr std::size_t kMostWords = Universe<kHoldLimit>::kWords;

}  // namespace take_set

// Take choices of the current actor at a stable MAIN decision. Empty exactly when
// no gem colour is in the bank.
class TakeSet {
public:
    explicit TakeSet(const State& state) {
        unsigned available = 0;
        unsigned plenty = 0;
        for (std::size_t color = 0; color < kGemColorCount; ++color) {
            if (state.bank_tokens[color] != 0) available |= 1U << color;
            if (state.bank_tokens[color] >= 4) plenty |= 1U << color;
        }
        // No official take, so no gain: not even the null move.
        if (available == 0) return;
        const PlayerState& player = state.players[state.current_player];
        int held = 0;
        for (const std::uint8_t count : player.tokens) held += count;
        switch (held) {
            case take_set::kHoldLimit: select<take_set::kHoldLimit>(player, available, plenty); return;
            case take_set::kHoldLimit - 1: select<take_set::kHoldLimit - 1>(player, available, plenty); return;
            case take_set::kHoldLimit - 2: select<take_set::kHoldLimit - 2>(player, available, plenty); return;
            default: break;
        }
        if (held > take_set::kHoldLimit) throw std::logic_error("a MAIN actor holds more than ten tokens");
        select<take_set::kNoReturnHeld>(player, available, plenty);
    }

    std::size_t size() const noexcept { return size_; }

    // Overwrite every field, including empty ones in recycled output rows.
    void write_choices(TurnChoice* first, const SlotMask eligible) const {
        for (std::size_t word = 0; word < words_; ++word) {
            for (std::uint64_t bits = bits_[word]; bits != 0; bits &= bits - 1) {
                TurnChoice& choice = *first++;
                choice = {};
                choice.primary.family = PrimaryFamily::Take;
                choice.primary.token_delta = deltas_[64 * word + std::countr_zero(bits)];
                choice.eligible_nobles = eligible;
            }
        }
    }

private:
    template <int Held>
    void select(const PlayerState& player, const unsigned available, const unsigned plenty) {
        using Table = take_set::Universe<Held>;
        const Table& table = take_set::kUniverse<Held>;
        deltas_ = table.deltas.data();
        words_ = Table::kWords;
        for (std::size_t word = 0; word < Table::kWords; ++word) {
            const std::size_t live = std::min<std::size_t>(64, Table::kSize - 64 * word);
            const std::uint64_t all = live == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << live) - 1;
            bits_[word] = all & ~table.partial[word];
        }
        const auto drop = [this](const typename Table::Bits& removed) {
            for (std::size_t word = 0; word < Table::kWords; ++word) bits_[word] &= ~removed[word];
        };
        for (std::size_t color = 0; color < kGemColorCount; ++color) {
            if (((available >> color) & 1U) == 0) {
                drop(table.gains[color]);
            } else if (((plenty >> color) & 1U) == 0) {
                drop(table.doubles[color]);
            }
        }
        if constexpr (Held > take_set::kNoReturnHeld) {
            for (std::size_t color = 0; color < kTokenColorCount; ++color) {
                const std::size_t kept = player.tokens[color];
                if (kept < take_set::kMostReturned) drop(table.returns[color][kept]);
            }
        }
        // At most two available colours: their one official take, kept even when it
        // leaves the hand below ten.
        const std::uint16_t official = table.partial_index[available];
        if (official != take_set::kNoEntry) bits_[official / 64] |= std::uint64_t{1} << (official % 64);
        for (std::size_t word = 0; word < Table::kWords; ++word) {
            size_ += static_cast<std::size_t>(std::popcount(bits_[word]));
        }
    }

    const TokenDelta* deltas_ = nullptr;
    std::array<std::uint64_t, take_set::kMostWords> bits_{};
    std::size_t words_ = 0;
    std::size_t size_ = 0;
};

}  // namespace splendor::detail
