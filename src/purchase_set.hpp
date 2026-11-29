#pragma once

#include "splendor/detail/payment.hpp"
#include "splendor/detail/turn.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <utility>
#include <vector>

#if defined(__x86_64__) && defined(__SSE2__)
#include <immintrin.h>
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

// The purchase family of a MAIN decision as one sorted word per purchase.
//
// Only purchases interleave on payment across different cards, so each is one key:
// family | six payment bytes (white first, gold last) | market position | bonus | card id.
// A position names one card, so its bonus and ID ride in the spare low bits without
// changing the order. Byte by byte, from the top:
//
//   63     family: set for a visible card, clear for the actor's reserve
//   56-62  white .. 24-31 black: the coloured tokens paid
//   16-23  gold paid
//   10-13  market position (tier-major; a reserve's position is its tier and reserve slot)
//   7-9    the card's bonus colour
//   0-6    the card id
//
// Every target -- the twelve market slots and the actor's reserves -- is quoted at once,
// two cards to a 128-bit vector, from one catalog word per card that already sits in this
// key layout (`catalog_word`). The minimum-gold payment of a card then needs no per-card
// extraction or byte reversal: subtract the hand's bonuses and tokens byte-wise, sum the
// shortfall into the gold byte and keep the card's identity bits.
namespace splendor::detail {

class PurchaseSet {
public:
    static constexpr std::uint64_t kVisibleBuy = std::uint64_t{1} << 63;

    // The card's cost in the key's coloured bytes and its identity in the low bits.
    static constexpr std::uint64_t catalog_word(const Card& card) noexcept {
        return key_bytes(card.cost) | (static_cast<std::uint64_t>(card.bonus) << 7) | card.id;
    }

    // Quotes every target of the acting seat of `state`, whose payment budget is `budget`.
    // Throws when the actor's own reserve carries no identity.
    PurchaseSet(const State& state, const Catalog& catalog, const PaymentBudget& budget) {
        const PlayerState& player = state.players[state.current_player];
        const Quoter quoter(budget);
        unsigned live = 0;
        for (std::size_t i = 0; i < kMarketSlotCount; ++i) {
            live |= static_cast<unsigned>(state.market_card_ids[i].has_value()) << i;
        }
        const auto quote_visible = [&] {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
            if (__builtin_cpu_supports("avx2")) {
                if (live == (1U << kMarketSlotCount) - 1) {
                    return budget.gold() ? quote_market<true, true>(state, catalog, budget, minimum_.data())
                                         : quote_market<true, false>(state, catalog, budget, minimum_.data());
                }
                return quote_market<false, true>(state, catalog, budget, minimum_.data());
            }
#endif
            unsigned over = 0;
            for (std::size_t index = 0; index < kMarketSlotCount; index += 2) {
                const auto& first = state.market_card_ids[index];
                const auto& second = state.market_card_ids[index + 1];
                over |= quoter.pair(
                    word(catalog, first.value_or(0)) | (index << 10),
                    word(catalog, second.value_or(0)) | ((index + 1) << 10),
                    kVisibleBuy, &minimum_[index]) << index;
            }
            return over;
        };
        unsigned unaffordable = quote_visible();
        market_ = live;
        std::array<std::uint64_t, kLanes - kMarketSlotCount> reserve_words{};
        std::size_t reserved = 0;
        for (std::size_t slot = 0; slot < player.reserves.size(); ++slot) {
            const auto& reserve = player.reserves[slot];
            if (!reserve) continue;
            ++reserved;
            if (!reserve->card_id) throw std::logic_error("the actor's reserve carries no identity");
            const auto position = market_index(reserve->tier, static_cast<std::uint8_t>(slot));
            reserve_words[slot] = word(catalog, *reserve->card_id) | (position << 10);
            live |= 1U << (kMarketSlotCount + slot);
        }
        can_reserve_ = reserved < kReserveSlotsPerPlayer;
        if (reserved) {
            for (std::size_t slot = 0; slot < reserve_words.size(); slot += 2) {
                const std::size_t lane = kMarketSlotCount + slot;
                unaffordable |= quoter.pair(reserve_words[slot], reserve_words[slot + 1], 0, &minimum_[lane]) << lane;
            }
        }

        std::size_t count = 0;
        // Ascending lanes: a key never moves up, so the compaction can share the buffer.
        for (unsigned lanes = live & ~unaffordable; lanes != 0; lanes &= lanes - 1) {
            minimum_[count++] = minimum_[std::countr_zero(lanes)];
        }
        keys_ = std::span<std::uint64_t>(minimum_.data(), count);
        if (budget.gold() != 0 && count != 0) add_alternatives(budget);
        if (keys_.size() <= kLanes) {
            sort_small();
        } else {
            std::sort(keys_.begin(), keys_.end());
        }
    }

    PurchaseSet(const PurchaseSet&) = delete;
    PurchaseSet& operator=(const PurchaseSet&) = delete;

    // Every purchase in ascending key order. A hand offering voluntary gold may keep its
    // keys in this thread's spill buffer, valid until its next `PurchaseSet`.
    std::span<const std::uint64_t> keys() const noexcept { return keys_; }
    // The occupied market slots, bit `i` for tier-major position `i`.
    unsigned market_mask() const noexcept { return market_; }
    // Whether the actor holds fewer reserves than the limit.
    bool can_reserve() const noexcept { return can_reserve_; }

private:
    // Twelve market slots, then the actor's reserve slots, two lanes to a vector.
    static constexpr std::size_t kLanes = 16;
    static constexpr std::uint64_t kIdentity = 0xffff;
    // The bytes below the coloured ones, which a hand's lanes saturate to zero.
    static constexpr std::uint64_t kBelowColors = 0xffffff;

    static_assert(kTokenColorCount == 6 && kGemColorCount == 5);
    static_assert(kMarketSlotsPerTier == 4 && kTierCount * kMarketSlotsPerTier <= 12);
    static_assert(kReserveSlotsPerPlayer <= kMarketSlotsPerTier);
    static_assert(kMarketSlotCount % 2 == 0 && kMarketSlotCount + kReserveSlotsPerPlayer <= kLanes);
    // An ID fits seven bits; a payment's coloured count, at most the hand's tokens of the
    // colour, stays below the family bit.
    static_assert(kCardCount <= 128 && gem_supply(kMaxPlayers) < 128);

    static constexpr std::uint64_t key_bytes(const std::array<std::uint8_t, kGemColorCount>& counts) noexcept {
        std::uint64_t bytes = 0;
        for (std::size_t color = 0; color < counts.size(); ++color) {
            bytes |= static_cast<std::uint64_t>(counts[color]) << (56 - 8 * color);
        }
        return bytes;
    }

    static std::uint64_t word(const Catalog& catalog, const std::uint16_t id) {
        if (id >= kCardCount) [[unlikely]] Catalog::throw_unknown_card();
        return catalog.purchase_words_[id];
    }

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    // Four target prices and their minimum payments in independent 64-bit lanes.
    // Dispatch once per board; do not require AVX2 in the installed library.
    template <bool Full, bool Gold>
    __attribute__((target("avx2"))) static unsigned quote_market(
        const State& state, const Catalog& catalog, const PaymentBudget& budget, std::uint64_t* keys) {
        static_assert(kMarketSlotCount % 4 == 0);
        const auto bonuses = _mm256_set1_epi64x(__builtin_bswap64(budget.bonus_bytes()) | kBelowColors);
        const auto held = _mm256_set1_epi64x(__builtin_bswap64(budget.available_bytes()) | kBelowColors);
        const auto gold = _mm256_set1_epi64x(budget.gold());
        const auto visible = _mm256_set1_epi64x(kVisibleBuy);
        const auto identity = _mm256_set1_epi64x(kIdentity);
        unsigned over = 0;
        for (unsigned i = 0; i < kMarketSlotCount; i += 4) {
            const auto price = [&](unsigned lane) {
                const auto& card = state.market_card_ids[lane];
                return word(catalog, Full ? *card : card.value_or(0)) | (lane << 10);
            };
            const auto cost = _mm256_set_epi64x(price(i + 3), price(i + 2), price(i + 1), price(i));
            const auto deficit = _mm256_subs_epu8(cost, held);
            const auto need = _mm256_subs_epu8(cost, bonuses);
            const auto source = _mm256_or_si256(_mm256_and_si256(cost, identity), visible);
            __m256i payment;
            if constexpr (Gold) {
                const auto paid = _mm256_sad_epu8(deficit, _mm256_setzero_si256());
                payment = _mm256_or_si256(_mm256_subs_epu8(need, deficit), _mm256_slli_epi64(paid, 16));
                const auto over_budget = _mm256_cmpgt_epi64(paid, gold);
                over |= static_cast<unsigned>(_mm256_movemask_pd(_mm256_castsi256_pd(over_budget))) << i;
            } else {
                payment = need;
                const auto affordable = _mm256_cmpeq_epi64(deficit, _mm256_setzero_si256());
                over |= (static_cast<unsigned>(_mm256_movemask_pd(_mm256_castsi256_pd(affordable))) ^ 15U) << i;
            }
            _mm256_storeu_si256(reinterpret_cast<__m256i*>(keys + i), _mm256_or_si256(payment, source));
        }
        return over;
    }
#endif

    // Two cards' minimum-gold payments against one hand. Per card: the deficits, cost
    // beyond bonuses and tokens, are paid in gold; the coloured payment is the cost beyond
    // bonuses, less the deficits. The hand's lanes hold its bonuses and bonuses plus tokens
    // in key layout, with the identity bytes saturated so a byte-wise shortfall clears them.
    class Quoter {
    public:
        explicit Quoter(const PaymentBudget& budget)
            : Quoter(
                  __builtin_bswap64(budget.bonus_bytes()) | kBelowColors,
                  __builtin_bswap64(budget.available_bytes()) | kBelowColors,
                  budget.gold()) {}

        // Writes the keys of cards `first` and `second`, given by their words and
        // positions, to `keys[0]` and `keys[1]` and returns the ones the hand cannot
        // afford as bits 0 and 1. An unaffordable key is arbitrary: a custom card's
        // deficits may overflow the gold byte.
        unsigned pair(std::uint64_t first, std::uint64_t second, std::uint64_t family, std::uint64_t* keys) const {
#if defined(__x86_64__) && defined(__SSE2__)
            const __m128i cost = _mm_set_epi64x(static_cast<long long>(second), static_cast<long long>(first));
            const __m128i deficits = _mm_subs_epu8(cost, available_);
            const __m128i colored = _mm_subs_epu8(_mm_subs_epu8(cost, bonuses_), deficits);
            const __m128i paid_gold = _mm_sad_epu8(deficits, _mm_setzero_si128());
            const __m128i key = _mm_or_si128(
                _mm_or_si128(colored, _mm_slli_epi64(paid_gold, 16)),
                _mm_or_si128(_mm_and_si128(cost, identity_), _mm_set1_epi64x(static_cast<long long>(family))));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(keys), key);
            // Each sum and the gold held fit the low 32 bits of their 64-bit lane.
            const int over = _mm_movemask_epi8(_mm_cmpgt_epi32(paid_gold, gold_));
            return static_cast<unsigned>((over & 1) | ((over >> 7) & 2));
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
            const uint64x2_t words = vcombine_u64(vcreate_u64(first), vcreate_u64(second));
            const uint8x16_t cost = vreinterpretq_u8_u64(words);
            const uint8x16_t deficits = vqsubq_u8(cost, available_);
            const uint8x16_t colored = vqsubq_u8(vqsubq_u8(cost, bonuses_), deficits);
            const uint64x2_t paid_gold = vpaddlq_u32(vpaddlq_u16(vpaddlq_u8(deficits)));
            const uint64x2_t key = vorrq_u64(
                vorrq_u64(vreinterpretq_u64_u8(colored), vshlq_n_u64(paid_gold, 16)),
                vorrq_u64(vandq_u64(words, identity_), vdupq_n_u64(family)));
            vst1q_u64(keys, key);
            // Narrow both all-ones-or-zero lanes into one word: bit 0 and bit 32.
            const std::uint64_t over = vget_lane_u64(vreinterpret_u64_u32(vmovn_u64(vcgtq_u64(paid_gold, gold_))), 0);
            return static_cast<unsigned>((over & 1) | ((over >> 31) & 2));
#else
            return quote(first, family, keys[0]) | quote(second, family, keys[1]) << 1;
#endif
        }

    private:
#if defined(__x86_64__) && defined(__SSE2__)
        Quoter(std::uint64_t bonuses, std::uint64_t available, unsigned gold)
            : bonuses_(_mm_set1_epi64x(static_cast<long long>(bonuses))),
              available_(_mm_set1_epi64x(static_cast<long long>(available))),
              identity_(_mm_set1_epi64x(static_cast<long long>(kIdentity))),
              gold_(_mm_set1_epi64x(gold)) {}
        __m128i bonuses_, available_, identity_, gold_;
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
        Quoter(std::uint64_t bonuses, std::uint64_t available, unsigned gold)
            : bonuses_(vreinterpretq_u8_u64(vdupq_n_u64(bonuses))),
              available_(vreinterpretq_u8_u64(vdupq_n_u64(available))),
              identity_(vdupq_n_u64(kIdentity)),
              gold_(vdupq_n_u64(gold)) {}
        uint8x16_t bonuses_, available_;
        uint64x2_t identity_, gold_;
#else
        Quoter(std::uint64_t bonuses, std::uint64_t available, unsigned gold)
            : bonuses_(bonuses), available_(available), gold_(gold) {}

        unsigned quote(std::uint64_t cost, std::uint64_t family, std::uint64_t& key) const {
            std::uint64_t colored = 0;
            unsigned paid_gold = 0;
            for (int shift = 24; shift < 64; shift += 8) {
                const unsigned count = (cost >> shift) & 255U;
                const unsigned bonus = (bonuses_ >> shift) & 255U;
                const unsigned held = (available_ >> shift) & 255U;
                const unsigned deficit = count > held ? count - held : 0;
                const unsigned need = count > bonus ? count - bonus : 0;
                colored |= static_cast<std::uint64_t>(need - deficit) << shift;
                paid_gold += deficit;
            }
            key = colored | (static_cast<std::uint64_t>(paid_gold) << 16) | (cost & kIdentity) | family;
            return paid_gold > gold_;
        }

        std::uint64_t bonuses_, available_;
        unsigned gold_;
#endif
    };

    // Keep short gold lists beside their minima; spill only on the first key
    // that actually outgrows the per-call buffer.
    void add_alternatives(const PaymentBudget& budget) {
        const auto minima = keys_.size();
        std::size_t used = minima;
        std::vector<std::uint64_t>* extra = nullptr;
        for (std::size_t i = 0; i < minima; ++i) {
            const auto key = minimum_[i];
            const auto minimum = __builtin_bswap64(key & ~(kVisibleBuy | kIdentity));
            const auto source = key & (kVisibleBuy | kIdentity);
            budget.alternatives(minimum, [&](const std::uint64_t payment) {
                const auto alternative = __builtin_bswap64(payment) | source;
                if (used < kLanes) {
                    minimum_[used++] = alternative;
                    return;
                }
                if (!extra) {
                    thread_local std::vector<std::uint64_t> spill;
                    spill.assign(minimum_.begin(), minimum_.end());
                    extra = &spill;
                }
                extra->push_back(alternative);
            });
        }
        keys_ = extra ? std::span<std::uint64_t>(*extra) : std::span<std::uint64_t>(minimum_.data(), used);
    }

    // Batcher's odd-even merge sort of `n` (a power of two) keys as compare-exchange pairs.
    template <std::size_t n>
    static constexpr auto merge_network() {
        constexpr std::size_t comparators = [] {
            std::size_t total = 0;
            for (std::size_t p = 1; p < n; p *= 2) {
                for (std::size_t k = p; k >= 1; k /= 2) {
                    for (std::size_t j = k % p; j + k < n; j += 2 * k) {
                        for (std::size_t i = 0; i < k && i + j + k < n; ++i) {
                            total += (i + j) / (2 * p) == (i + j + k) / (2 * p);
                        }
                    }
                }
            }
            return total;
        }();
        std::array<std::pair<std::uint8_t, std::uint8_t>, comparators> pairs{};
        std::size_t next = 0;
        for (std::size_t p = 1; p < n; p *= 2) {
            for (std::size_t k = p; k >= 1; k /= 2) {
                for (std::size_t j = k % p; j + k < n; j += 2 * k) {
                    for (std::size_t i = 0; i < k && i + j + k < n; ++i) {
                        if ((i + j) / (2 * p) == (i + j + k) / (2 * p)) {
                            pairs[next++] = {static_cast<std::uint8_t>(i + j), static_cast<std::uint8_t>(i + j + k)};
                        }
                    }
                }
            }
        }
        return pairs;
    }

    // Sorts `n` keys, padded with the largest word, with a branch-free network: keys are
    // distinct and their order unpredictable, so compare-exchanges beat insertion.
    template <std::size_t n>
    static void sort_network(std::uint64_t* keys) {
        static constexpr auto kPairs = merge_network<n>();
        std::array<std::uint64_t, n> lanes;
        std::copy_n(keys, n, lanes.begin());
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            const auto exchange = [&](const std::size_t low, const std::size_t high) {
                const std::uint64_t a = lanes[low], b = lanes[high];
                lanes[low] = a < b ? a : b;
                lanes[high] = a < b ? b : a;
            };
            (exchange(kPairs[I].first, kPairs[I].second), ...);
        }(std::make_index_sequence<kPairs.size()>{});
        std::copy_n(lanes.begin(), n, keys);
    }

    // The keys lie in `minimum_`; the lanes past them up to the network's width take
    // the padding.
    void sort_small() {
        const std::size_t count = keys_.size();
        if (count <= 1) return;
        const std::size_t width = count <= 4 ? 4 : count <= 8 ? 8 : kLanes;
        std::fill(minimum_.begin() + count, minimum_.begin() + width, ~std::uint64_t{0});
        if (width == 4) {
            sort_network<4>(minimum_.data());
        } else if (width == 8) {
            sort_network<8>(minimum_.data());
        } else {
            sort_network<kLanes>(minimum_.data());
        }
    }

    alignas(16) std::array<std::uint64_t, kLanes> minimum_;
    std::span<std::uint64_t> keys_;
    unsigned market_ = 0;
    bool can_reserve_ = false;
};

}  // namespace splendor::detail
