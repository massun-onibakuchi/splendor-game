#pragma once

#include "splendor/contracts.hpp"

#include <array>
#include <algorithm>
#include <cstdint>
#include <cstring>

#if defined(__x86_64__) && defined(__SSE2__)
#include <emmintrin.h>
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
#include <arm_neon.h>
#endif

// Five unsigned gem counts. Never read the sixth byte of a five-byte cost.
namespace splendor::detail::gem_lanes {
#if (defined(__x86_64__) && defined(__SSE2__)) || (defined(__AARCH64EL__) && defined(__ARM_NEON))
inline std::uint64_t load_five(const std::uint8_t* p) {
    static_assert(kGemColorCount == 5);
    std::uint32_t first;
    std::memcpy(&first, p, sizeof(first));
    return first | (static_cast<std::uint64_t>(p[4]) << 32);
}
#endif

#if defined(__x86_64__) && defined(__SSE2__)
using Counts = __m128i;
inline Counts load(const std::uint8_t* p) { return _mm_cvtsi64_si128(load_five(p)); }
inline Counts add(Counts a, Counts b) { return _mm_adds_epu8(a, b); }
inline Counts shortfall(Counts cost, Counts available) { return _mm_subs_epu8(cost, available); }
inline int sum(Counts a) { return _mm_cvtsi128_si32(_mm_sad_epu8(a, _mm_setzero_si128())); }
inline std::uint64_t bytes(Counts a) { return static_cast<std::uint64_t>(_mm_cvtsi128_si64(a)); }
#elif defined(__AARCH64EL__) && defined(__ARM_NEON)
using Counts = uint8x8_t;
inline Counts load(const std::uint8_t* p) { return vcreate_u8(load_five(p)); }
inline Counts add(Counts a, Counts b) { return vqadd_u8(a, b); }
inline Counts shortfall(Counts cost, Counts available) { return vqsub_u8(cost, available); }
inline int sum(Counts a) { return vaddlv_u8(a); }
inline std::uint64_t bytes(Counts a) { return vget_lane_u64(vreinterpret_u64_u8(a), 0); }
#else
using Counts = std::array<std::uint8_t, kGemColorCount>;
inline Counts load(const std::uint8_t* p) {
    Counts a;
    std::copy_n(p, a.size(), a.begin());
    return a;
}
inline Counts add(Counts a, Counts b) {
    for (std::size_t i = 0; i < a.size(); ++i) a[i] = static_cast<std::uint8_t>(std::min(255, a[i] + b[i]));
    return a;
}
inline Counts shortfall(Counts cost, Counts available) {
    for (std::size_t i = 0; i < cost.size(); ++i) cost[i] = static_cast<std::uint8_t>(std::max(0, cost[i] - available[i]));
    return cost;
}
inline int sum(Counts a) {
    int result = 0;
    for (auto n : a) result += n;
    return result;
}
inline std::uint64_t bytes(Counts a) {
    std::uint64_t result = 0;
    for (std::size_t i = 0; i < a.size(); ++i) result |= static_cast<std::uint64_t>(a[i]) << (8 * i);
    return result;
}
#endif
}  // namespace splendor::detail::gem_lanes
