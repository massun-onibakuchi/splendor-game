#pragma once

#include "splendor/detail/turn.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

#if defined(__x86_64__) && defined(__SSE2__)
#include <emmintrin.h>
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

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

// The largest gain is three tokens, so a hand of at most seven never returns any: every
// such hand shares the universe of seven.
inline constexpr int kNoReturnHeld = kHoldLimit - kMaxTake;
// The largest return: three tokens, from a hand of ten taking three.
inline constexpr std::size_t kMostReturned = kHoldLimit - kNoReturnHeld;

// A colour count array read as one word, colour `c` in byte lane `c`. Every lane test below
// is exact for any byte value and never carries into another lane.
inline constexpr std::uint64_t kLaneOnes = 0x0101010101010101ULL;
inline constexpr std::uint64_t kLaneHighs = 0x80 * kLaneOnes;
inline constexpr std::uint64_t kLaneLows = 0x7f * kLaneOnes;
inline constexpr std::uint64_t kGemLanes = (std::uint64_t{1} << (8 * kGemColorCount)) - 1;
static_assert(kTokenColorCount <= 8);

// The loads never read beyond the six counts.
inline std::uint64_t color_lanes(const std::array<std::uint8_t, kTokenColorCount>& counts) noexcept {
    if constexpr (std::endian::native == std::endian::little && kTokenColorCount == 6) {
        std::uint32_t low;
        std::uint16_t high;
        std::memcpy(&low, counts.data(), sizeof(low));
        std::memcpy(&high, counts.data() + sizeof(low), sizeof(high));
        return low | (std::uint64_t{high} << 32);
    }
    std::uint64_t lanes = 0;
    for (std::size_t color = 0; color < kTokenColorCount; ++color) {
        lanes |= std::uint64_t{counts[color]} << (8 * color);
    }
    return lanes;
}

// The lanes holding at least `least` (1-127), as their high bits.
constexpr std::uint64_t lanes_at_least(const std::uint64_t lanes, const std::uint64_t least) noexcept {
    return (((lanes & kLaneLows) + (0x80 - least) * kLaneOnes) | lanes) & kLaneHighs;
}

// Lane `c`'s high bit as bit `c`: one multiply moves each lane's bit to its own top-byte
// position, and no two partial products meet.
constexpr unsigned lane_mask(const std::uint64_t highs) noexcept {
    return static_cast<unsigned>(((highs >> 7) * 0x0102040810204080ULL) >> 56);
}

// Count a selected universe, at most five words. Baseline x86 binaries also
// serve older CPUs: select the hardware instruction only when available.
#if defined(__x86_64__) && !defined(__POPCNT__) && (defined(__GNUC__) || defined(__clang__))
template <std::size_t Words>
__attribute__((target("popcnt"))) std::size_t hardware_count(const std::uint64_t* bits) noexcept {
    std::size_t count = 0;
    for (std::size_t w = 0; w < Words; ++w) count += __builtin_popcountll(bits[w]);
    return count;
}
#endif
template <std::size_t Words, std::size_t Size>
std::size_t count_bits(const std::array<std::uint64_t, Size>& bits) noexcept {
    static_assert(Words <= Size);
#if defined(__x86_64__) && !defined(__POPCNT__) && (defined(__GNUC__) || defined(__clang__))
    if (__builtin_cpu_supports("popcnt")) return hardware_count<Words>(bits.data());
#endif
    std::size_t count = 0;
    for (std::size_t w = 0; w < Words; ++w) count += std::popcount(bits[w]);
    return count;
}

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
        if (gained < kMaxTake) {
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

    // Every group's state from the hand's colour lanes: clamp each lane, then one multiply
    // by the digit weights `kRadix^2, kRadix, 1` leaves a group's radix-`kRadix` number,
    // its first colour the lowest digit, in its last colour's lane. No product lane exceeds
    // `kRadix^3 - 1`, so none carries into the next.
    static constexpr std::array<std::size_t, kGroups> group_states(const std::uint64_t tokens) noexcept {
        static_assert(kClamp != 0 && kGroupStates <= 0x100);
        constexpr std::uint64_t weights = [] {
            std::uint64_t sum = 0;
            std::uint64_t weight = 1;
            for (std::size_t lane = kGroupColors; lane-- > 0; weight *= kRadix) sum |= weight << (8 * lane);
            return sum;
        }();
        const std::uint64_t over = (lanes_at_least(tokens, kClamp) >> 7) * 0xff;
        const std::uint64_t digits = ((tokens & ~over) | (kClamp * kLaneOnes & over)) * weights;
        std::array<std::size_t, kGroups> states{};
        for (std::size_t group = 0; group < kGroups; ++group) {
            states[group] = (digits >> (8 * (kGroupColors * group + kGroupColors - 1))) & 0xff;
        }
        return states;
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
        if (!twice && gained < kMaxTake && Held + gained < kHoldLimit) {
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

// A selected delta constructs one complete 8-byte row. No zero-fill pass over the
// destination precedes it. The three overflow universes need 481 prototypes (3.8 KB).
template <int Held>
inline constexpr auto kTakeRows = [] {
    std::array<TurnChoice, Universe<Held>::kSize> rows{};
    for (std::size_t i = 0; i < rows.size(); ++i) rows[i] = TurnChoice::take(kUniverse<Held>.deltas[i]);
    return rows;
}();
inline constexpr std::size_t kMostWords = Universe<kHoldLimit>::kWords;

// With no returns, the entire ordered suffix is fixed by the bank alone.
// Store only the rows of realizable (plenty ⊆ available) pairs, shared by all
// games and seats. A contiguous copy constructs those output rows exactly once.
struct BankSlice {
    std::uint16_t first{};
    std::uint8_t count{};
};
inline constexpr unsigned kBankMasks = 1U << kGemColorCount;
constexpr std::uint64_t bank_bits(unsigned available, unsigned plenty) {
    const auto& table = kUniverse<kNoReturnHeld>;
    return table.by_available[available][0] & table.by_plenty[plenty][0];
}
inline constexpr auto kBankSlices = [] {
    std::array<BankSlice, kBankMasks * kBankMasks> slices{};
    unsigned offset = 0;
    for (unsigned a = 0; a < kBankMasks; ++a) {
        for (unsigned p = 0; p < kBankMasks; ++p) {
            if (p & ~a) continue;
            const auto count = static_cast<std::uint8_t>(std::popcount(bank_bits(a, p)));
            slices[a * kBankMasks + p] = {static_cast<std::uint16_t>(offset), count};
            offset += count;
        }
    }
    return slices;
}();
inline constexpr auto kBankRows = [] {
    constexpr auto last = kBankSlices.back();
    std::array<TurnChoice, last.first + last.count> rows{};
    std::size_t row = 0;
    for (unsigned a = 0; a < kBankMasks; ++a) {
        for (unsigned p = 0; p < kBankMasks; ++p) {
            if (p & ~a) continue;
            for (auto bits = bank_bits(a, p); bits; bits &= bits - 1) {
                rows[row++] = TurnChoice::take(kUniverse<kNoReturnHeld>.deltas[std::countr_zero(bits)]);
            }
        }
    }
    return rows;
}();
static_assert(kBankRows.size() < 65536);

}  // namespace take_set

// Take choices of the current actor at a stable MAIN decision. Empty exactly when
// no gem colour is in the bank.
class TakeSet {
public:
    explicit TakeSet(const State& state) {
        using namespace take_set;
        const auto bank = color_lanes(state.bank_tokens) & kGemLanes;
        const auto& hand = state.players[state.current_player].tokens;
        const auto tokens = color_lanes(hand);
#if defined(__x86_64__) && defined(__SSE2__)
        const auto piles = _mm_cvtsi64_si128(bank);
        const auto zero = _mm_setzero_si128();
        const unsigned available = ~_mm_movemask_epi8(_mm_cmpeq_epi8(piles, zero)) & 31U;
        const auto threshold = _mm_set1_epi8(kDoubleThreshold);
        const unsigned plenty = _mm_movemask_epi8(
            _mm_cmpeq_epi8(_mm_min_epu8(piles, threshold), threshold)) & 31U;
        const auto held = _mm_cvtsi128_si32(_mm_sad_epu8(_mm_cvtsi64_si128(tokens), zero));
#else
        const unsigned available = lane_mask(lanes_at_least(bank, 1));
        const unsigned plenty = lane_mask(lanes_at_least(bank, kDoubleThreshold));
#if defined(__AARCH64EL__) && defined(__ARM_NEON)
        const auto held = vaddlv_u8(vcreate_u8(tokens));
#else
        int held = 0;
        for (auto n : hand) held += n;
#endif
#endif
        if (held > kHoldLimit) throw std::logic_error("a MAIN actor holds more than ten tokens");
        switch (held) {
            case kHoldLimit: select<kHoldLimit>(tokens, available, plenty); return;
            case kHoldLimit - 1: select<kHoldLimit - 1>(tokens, available, plenty); return;
            case kHoldLimit - 2: select<kHoldLimit - 2>(tokens, available, plenty); return;
            default: {
                const auto slice = kBankSlices[available * kBankMasks + plenty];
                bank_rows_ = kBankRows.data() + slice.first;
                size_ = slice.count;
                return;
            }
        }
    }

    std::size_t size() const noexcept { return size_; }

    // The caller reserved space for the whole decision. Construct the suffix
    // directly from the bank table or from the selected hand-dependent deltas.
    void append(std::vector<TurnChoice>& choices, SlotMask eligible) const {
        if (size_ == 0) return;
        const auto prefix = choices.size();
        const auto count = prefix + size_;
        const std::uint64_t noble_bits = static_cast<std::uint64_t>(eligible) << TurnChoice::kEligibleShift;
        if (bank_rows_) {
            choices.resize(count);
            TurnChoice* dst = choices.data() + prefix;
            if (!noble_bits) {
                std::memcpy(dst, bank_rows_, size_ * sizeof(TurnChoice));
            } else {
                for (std::size_t i = 0; i < size_; ++i) {
                    dst[i] = TurnChoice(bank_rows_[i].raw() | noble_bits);
                }
            }
            return;
        }
        choices.resize(count);
        TurnChoice* dst = choices.data() + prefix;
        for (std::size_t word = 0; word < words_; ++word) {
            const TurnChoice* base = rows_ + 64 * word;
            for (std::uint64_t bits = bits_[word]; bits != 0; bits &= bits - 1) {
                *dst++ = TurnChoice(base[std::countr_zero(bits)].raw() | noble_bits);
            }
        }
    }

private:
    template <int Held>
    void select(const std::uint64_t tokens, const unsigned available, const unsigned plenty) {
        using Table = take_set::Universe<Held>;
        const Table& table = take_set::kUniverse<Held>;
        const typename Table::Bits& gains = table.by_available[available];
        const typename Table::Bits& doubles = table.by_plenty[plenty];
        rows_ = take_set::kTakeRows<Held>.data();
        words_ = Table::kWords;
        if constexpr (Table::kGroupStates == 0) {
            for (std::size_t word = 0; word < Table::kWords; ++word) bits_[word] = gains[word] & doubles[word];
        } else {
            const auto states = Table::group_states(tokens);
            const typename Table::Bits& kept_low = table.by_kept[0][states[0]];
            const typename Table::Bits& kept_high = table.by_kept[1][states[1]];
            for (std::size_t word = 0; word < Table::kWords; ++word) {
                bits_[word] = gains[word] & doubles[word] & kept_low[word] & kept_high[word];
            }
        }
        size_ = take_set::count_bits<Table::kWords>(bits_);
    }

    const TurnChoice* bank_rows_ = nullptr;
    const TurnChoice* rows_ = nullptr;
    // Only the selected universe's first `words_` words are written or read.
    std::array<std::uint64_t, take_set::kMostWords> bits_;
    std::size_t words_ = 0;
    std::size_t size_ = 0;
};

}  // namespace splendor::detail
