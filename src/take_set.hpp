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
// compile-time universe, sorted by choice key, and the legal subset under each factor of a
// decision: the colours in the bank, the colours a double may take, and the held counts of
// each group of three colours. A decision selects its takes by intersecting four rows: no
// per-call enumeration, sort, per-colour branch or cache.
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

// Held counts are tested three colours at a time: one row per group of the six.
inline constexpr std::size_t kGroupColors = 3;
inline constexpr std::size_t kGroups = kTokenColorCount / kGroupColors;
static_assert(kGroups == 2 && kGroups * kGroupColors == kTokenColorCount);

// The universe of a hand of `Held` tokens, in ascending choice-key order, and its legal
// subset under each factor of a decision. An entry is legal exactly when every factor's
// row holds it.
template <int Held>
struct Universe {
    static constexpr std::size_t kSize = universe_size(Held);
    static constexpr std::size_t kWords = (kSize + 63) / 64;
    using Bits = std::array<std::uint64_t, kWords>;
    // The hand returns at most `kClamp` tokens, so holding more of a colour limits nothing:
    // a held count clamps to it and is one radix-`kRadix` digit of its group's state. A
    // hand that never returns has no group state at all.
    static constexpr std::size_t kClamp = Held - kNoReturnHeld;
    static constexpr std::size_t kRadix = kClamp + 1;
    static constexpr std::size_t kGroupStates = [] {
        std::size_t states = kClamp == 0 ? 0 : 1;
        for (std::size_t color = 0; color < kGroupColors; ++color) states *= kRadix;
        return states;
    }();

    // The clamped held counts of a group's colours, its first colour the lowest digit.
    static constexpr std::size_t group_state(
        const std::array<std::uint8_t, kTokenColorCount>& tokens,
        const std::size_t group) {
        std::size_t state = 0;
        for (std::size_t color = kGroupColors * (group + 1); color-- > kGroupColors * group;) {
            state = state * kRadix + std::min<std::size_t>(tokens[color], kClamp);
        }
        return state;
    }

    std::array<TokenDelta, kSize> deltas{};
    // `by_available[A]`, `A` the colours in the bank: every gain colour in `A`. A gain of
    // one or two distinct colours that leaves the hand below ten is legal only as the
    // official take of every available colour, its colours exactly `A`; and with no colour
    // available there is no official take, so no gain: not even the null move.
    std::array<Bits, std::size_t{1} << kGemColorCount> by_available{};
    // `by_plenty[P]`, `P` the colours with four in the bank: a gain of two of one colour
    // only of a colour in `P`.
    std::array<Bits, std::size_t{1} << kGemColorCount> by_plenty{};
    // `by_kept[g][s]`: no colour of group `g` returned beyond its held count in state `s`.
    std::array<std::array<Bits, kGroupStates>, kGroups> by_kept{};
};

template <int Held>
consteval Universe<Held> build_universe() {
    using Table = Universe<Held>;
    using Bits = typename Table::Bits;
    Table table;
    // One bitset per per-colour test, combined into the factor rows below.
    Bits all{};
    // Gains of one or two distinct colours that leave the hand below ten.
    Bits partial{};
    // `G[c] >= 1`.
    std::array<Bits, kGemColorCount> gains{};
    // `G[c] == 2`.
    std::array<Bits, kGemColorCount> doubles{};
    // `over[c][k]`: `R[c] > k`.
    std::array<std::array<Bits, kMostReturned>, kTokenColorCount> over{};
    // The partial entry of each gain colour set, or `kSize`; partial gains never return,
    // so a colour set has at most one.
    std::array<std::size_t, std::size_t{1} << kGemColorCount> partial_index{};
    partial_index.fill(Table::kSize);
    std::size_t index = 0;
    auto add = [&](const TokenDelta& entry) {
        table.deltas[index] = entry;
        const std::size_t word = index / 64;
        const std::uint64_t bit = std::uint64_t{1} << (index % 64);
        all[word] |= bit;
        unsigned gain_colors = 0;
        int gained = 0;
        bool twice = false;
        for (std::size_t color = 0; color < kGemColorCount; ++color) {
            if (entry[color] <= 0) continue;
            gain_colors |= 1U << color;
            gained += entry[color];
            gains[color][word] |= bit;
            if (entry[color] == 2) {
                twice = true;
                doubles[color][word] |= bit;
            }
        }
        for (std::size_t color = 0; color < kTokenColorCount; ++color) {
            for (std::size_t kept = 0; kept < kMostReturned; ++kept) {
                if (-entry[color] > static_cast<int>(kept)) over[color][kept][word] |= bit;
            }
        }
        if (!twice && gained < 3 && Held + gained < kHoldLimit) {
            partial[word] |= bit;
            partial_index[gain_colors] = index;
        }
        ++index;
    };
    TokenDelta delta{};
    visit_universe(Held, delta, 0, 0, false, 0, add);

    const auto remove = [](Bits& row, const Bits& removed) {
        for (std::size_t word = 0; word < Table::kWords; ++word) row[word] &= ~removed[word];
    };
    // `by_available[0]` stays empty.
    for (std::size_t set = 1; set < table.by_available.size(); ++set) {
        Bits& row = table.by_available[set];
        row = all;
        remove(row, partial);
        for (std::size_t color = 0; color < kGemColorCount; ++color) {
            if (((set >> color) & 1U) == 0) remove(row, gains[color]);
        }
        const std::size_t official = partial_index[set];
        if (official != Table::kSize) row[official / 64] |= std::uint64_t{1} << (official % 64);
    }
    for (std::size_t set = 0; set < table.by_plenty.size(); ++set) {
        Bits& row = table.by_plenty[set];
        row = all;
        for (std::size_t color = 0; color < kGemColorCount; ++color) {
            if (((set >> color) & 1U) == 0) remove(row, doubles[color]);
        }
    }
    for (std::size_t group = 0; group < kGroups; ++group) {
        for (std::size_t state = 0; state < Table::kGroupStates; ++state) {
            Bits& row = table.by_kept[group][state];
            row = all;
            std::size_t digits = state;
            for (std::size_t color = kGroupColors * group; color < kGroupColors * (group + 1); ++color) {
                const std::size_t kept = digits % Table::kRadix;
                digits /= Table::kRadix;
                if (kept < Table::kClamp) remove(row, over[color][kept]);
            }
        }
    }
    return table;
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
            available |= static_cast<unsigned>(state.bank_tokens[color] != 0) << color;
            plenty |= static_cast<unsigned>(state.bank_tokens[color] >= 4) << color;
        }
        const PlayerState& player = state.players[state.current_player];
        int held = 0;
        for (const std::uint8_t count : player.tokens) held += count;
        switch (held) {
            case take_set::kHoldLimit: select<take_set::kHoldLimit>(player.tokens, available, plenty); return;
            case take_set::kHoldLimit - 1: select<take_set::kHoldLimit - 1>(player.tokens, available, plenty); return;
            case take_set::kHoldLimit - 2: select<take_set::kHoldLimit - 2>(player.tokens, available, plenty); return;
            default: break;
        }
        if (held > take_set::kHoldLimit) throw std::logic_error("a MAIN actor holds more than ten tokens");
        select<take_set::kNoReturnHeld>(player.tokens, available, plenty);
    }

    std::size_t size() const noexcept { return size_; }

    // Fills `size()` rows from `first` in choice-key order, writing only the token delta
    // and the eligible nobles. Precondition: every row is a freshly default-constructed
    // `TurnChoice` -- a MAIN `Take` with every other field empty -- as after `clear()`
    // and `resize()` of the output.
    void write_choices(TurnChoice* first, const SlotMask eligible) const {
        static_assert(PrimaryFamily{} == PrimaryFamily::Take && DecisionPhase{} == DecisionPhase::Main);
        for (std::size_t word = 0; word < words_; ++word) {
            for (std::uint64_t bits = bits_[word]; bits != 0; bits &= bits - 1) {
                TurnChoice& choice = *first++;
                choice.primary.token_delta = deltas_[64 * word + std::countr_zero(bits)];
                choice.eligible_nobles = eligible;
            }
        }
    }

private:
    template <int Held>
    void select(
        const std::array<std::uint8_t, kTokenColorCount>& tokens,
        const unsigned available,
        const unsigned plenty) {
        using Table = take_set::Universe<Held>;
        const Table& table = take_set::kUniverse<Held>;
        const typename Table::Bits& gains = table.by_available[available];
        const typename Table::Bits& doubles = table.by_plenty[plenty];
        deltas_ = table.deltas.data();
        words_ = Table::kWords;
        if constexpr (Table::kGroupStates == 0) {
            for (std::size_t word = 0; word < Table::kWords; ++word) bits_[word] = gains[word] & doubles[word];
        } else {
            const typename Table::Bits& kept_low = table.by_kept[0][Table::group_state(tokens, 0)];
            const typename Table::Bits& kept_high = table.by_kept[1][Table::group_state(tokens, 1)];
            for (std::size_t word = 0; word < Table::kWords; ++word) {
                bits_[word] = gains[word] & doubles[word] & kept_low[word] & kept_high[word];
            }
        }
        size_ = 0;
        for (std::size_t word = 0; word < Table::kWords; ++word) {
            size_ += static_cast<std::size_t>(std::popcount(bits_[word]));
        }
    }

    const TokenDelta* deltas_ = nullptr;
    // Only the selected universe's first `words_` words are written or read.
    std::array<std::uint64_t, take_set::kMostWords> bits_;
    std::size_t words_ = 0;
    std::size_t size_ = 0;
};

}  // namespace splendor::detail
