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

// One static key-ordered gain/give universe per hand size. Intersect two bank
// masks and two holding masks for legality; no enumeration or sort at runtime.
namespace splendor::detail {
namespace take_set {

// At most seven held: no returns, same universe as seven.
inline constexpr int kNoReturnHeld = kHoldLimit - kMaxTake;
inline constexpr std::size_t kMostReturned = kHoldLimit - kNoReturnHeld;

// Byte lane c holds color c; lane tests never carry.
inline constexpr std::uint64_t kLaneOnes = 0x0101010101010101ULL;
inline constexpr std::uint64_t kLaneHighs = 0x80 * kLaneOnes;
inline constexpr std::uint64_t kLaneLows = 0x7f * kLaneOnes;
inline constexpr std::uint64_t kGemLanes = (std::uint64_t{1} << (8 * kGemColorCount)) - 1;
static_assert(kTokenColorCount <= 8);

// Never read past the six counts.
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

// High bits of lanes ≥ least (1–127).
constexpr std::uint64_t lanes_at_least(const std::uint64_t lanes, const std::uint64_t least) noexcept {
    return (((lanes & kLaneLows) + (0x80 - least) * kLaneOnes) | lanes) & kLaneHighs;
}

// Multiply packs lane c's high bit into bit c without overlaps.
constexpr unsigned lane_mask(const std::uint64_t highs) noexcept {
    return static_cast<unsigned>(((highs >> 7) * 0x0102040810204080ULL) >> 56);
}

// Runtime dispatch preserves baseline x86 support.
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

// Visit key digits -1, -2, -3, 0, 1, 2 per color. Keep exact overflow returns; null only at ten.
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

inline constexpr std::size_t kGroupColors = 3;
inline constexpr std::size_t kGroups = kTokenColorCount / kGroupColors;
static_assert(kGroups == 2 && kGroups * kGroupColors == kTokenColorCount);

// Entries are legal in the intersection of all factor rows.
template <int Held>
struct Universe {
    static constexpr std::size_t kSize = universe_size(Held);
    static constexpr std::size_t kWords = (kSize + 63) / 64;
    using Bits = std::array<std::uint64_t, kWords>;
    // Clamp held counts to maximum return; hands without returns need no group state.
    static constexpr std::size_t kClamp = Held - kNoReturnHeld;
    static constexpr std::size_t kRadix = kClamp + 1;
    static constexpr std::size_t kGroupStates = [] {
        std::size_t states = kClamp == 0 ? 0 : 1;
        for (std::size_t color = 0; color < kGroupColors; ++color) states *= kRadix;
        return states;
    }();

    // Clamp lanes, then pack three radix digits by multiplication without carries.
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
    // Partial gain below ten needs all available colors. Empty bank allows no take, even null.
    std::array<Bits, std::size_t{1} << kGemColorCount> by_available{};
    // Doubles require four in bank.
    std::array<Bits, std::size_t{1} << kGemColorCount> by_plenty{};
    // Each group's returns stay within held counts.
    std::array<std::array<Bits, kGroupStates>, kGroups> by_kept{};
};

template <int Held>
consteval Universe<Held> build_universe() {
    using Table = Universe<Held>;
    using Bits = typename Table::Bits;
    Table table;
    Bits all{};
    Bits partial{};
    std::array<Bits, kGemColorCount> gains{};
    std::array<Bits, kGemColorCount> doubles{};
    std::array<std::array<Bits, kMostReturned>, kTokenColorCount> over{};
    // At most one partial entry per color set: partial gains never return.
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

// Universe sizes sum gain shapes × return counts; at ten include null.
static_assert(Universe<7>::kSize == 30);
static_assert(Universe<8>::kSize == 50);
static_assert(Universe<9>::kSize == 130);
static_assert(Universe<10>::kSize == 301);

// Prepacked 8-byte choices avoid destination zero-fill.
template <int Held>
inline constexpr auto kTakeRows = [] {
    std::array<TurnChoice, Universe<Held>::kSize> rows{};
    for (std::size_t i = 0; i < rows.size(); ++i) rows[i] = TurnChoice::take(kUniverse<Held>.deltas[i]);
    return rows;
}();
inline constexpr std::size_t kMostWords = Universe<kHoldLimit>::kWords;

// Return-free rows share realizable bank combinations (plenty ⊆ available).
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

// Empty only when the bank holds no gems.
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

    // Caller reserved the entire decision; construct the take suffix directly.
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
    // Only the first words_ lanes are initialized.
    std::array<std::uint64_t, take_set::kMostWords> bits_;
    std::size_t words_ = 0;
    std::size_t size_ = 0;
};

}  // namespace splendor::detail
