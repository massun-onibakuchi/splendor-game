#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
#include <immintrin.h>
#elif defined(__AARCH64EL__) && defined(__ARM_FEATURE_CRYPTO)
#include <arm_neon.h>
#endif

// FIPS 180-4 SHA-256: the one implementation of the engine and everything built on it.
//
// It works on 32-bit words and uses hardware SHA-256 instructions when supported by the
// host CPU (runtime-dispatched SHA-NI on x86_64, ARMv8 crypto on AArch64), falling back
// to portable scalar rounds elsewhere. A caller that knows a preimage's first blocks may
// resume from their cached state (`compress`, `finish`). A `Sha256` instance streams bytes
// of any length (files, payloads); `hex` formats a digest as lowercase hexadecimal.
namespace splendor {

class Sha256 {
public:
    // A digest, or the running state: eight big-endian words.
    using Digest = std::array<std::uint32_t, 8>;
    static constexpr std::size_t kBlockSize = 64;

    static constexpr Digest kInitial{
        0x6a09e667U, 0xbb67ae85U, 0x3c6ef372U, 0xa54ff53aU,
        0x510e527fU, 0x9b05688cU, 0x1f83d9abU, 0x5be0cd19U};

    // Advances `state` over one 64-byte block.
    static void compress(Digest& state, const unsigned char* block) noexcept {
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
        static const bool kUseShaNi =
            __builtin_cpu_supports("sha") && __builtin_cpu_supports("sse4.1");
        if (kUseShaNi) {
            compress_shani(state, block);
            return;
        }
#elif defined(__AARCH64EL__) && defined(__ARM_FEATURE_CRYPTO)
        compress_arm(state, block);
        return;
#endif
        compress_scalar(state, block);
    }

    // The digest of `message` given `state`, the state after its first `offset` bytes (a
    // multiple of the block size).
    static Digest finish(Digest state, const std::string_view message, std::size_t offset) noexcept {
        const auto* bytes = reinterpret_cast<const unsigned char*>(message.data());
        for (; offset + kBlockSize <= message.size(); offset += kBlockSize) {
            compress(state, bytes + offset);
        }
        return pad(state, bytes + offset, message.size() - offset, message.size());
    }

    // The digest of `message`.
    static Digest digest(const std::string_view message) noexcept {
        return finish(kInitial, message, 0);
    }

    // `digest` as 64 lowercase hexadecimal characters.
    static std::string hex(const Digest& digest) {
        static constexpr char kHex[] = "0123456789abcdef";
        std::string out(64, '0');
        for (std::size_t word = 0; word < digest.size(); ++word) {
            for (std::size_t nibble = 0; nibble < 8; ++nibble) {
                out[8 * word + nibble] = kHex[(digest[word] >> (28U - 4U * nibble)) & 0xFU];
            }
        }
        return out;
    }

    // Streaming: `update` with consecutive pieces, then `finish` once.
    Sha256& update(const std::string_view piece) noexcept {
        if (piece.empty()) return *this;
        const auto* bytes = reinterpret_cast<const unsigned char*>(piece.data());
        std::size_t size = piece.size();
        length_ += size;
        if (buffered_ != 0) {
            const std::size_t take = std::min(kBlockSize - buffered_, size);
            std::memcpy(buffer_.data() + buffered_, bytes, take);
            buffered_ += take;
            bytes += take;
            size -= take;
            if (buffered_ < kBlockSize) return *this;
            compress(state_, buffer_.data());
            buffered_ = 0;
        }
        for (; size >= kBlockSize; bytes += kBlockSize, size -= kBlockSize) {
            compress(state_, bytes);
        }
        if (size != 0) std::memcpy(buffer_.data(), bytes, size);
        buffered_ = size;
        return *this;
    }

    Digest finish() const noexcept { return pad(state_, buffer_.data(), buffered_, length_); }

private:
#if defined(__x86_64__) && (defined(__GNUC__) || defined(__clang__))
    __attribute__((target("sha,sse4.1"))) static void compress_shani(
        Digest& state, const unsigned char* block) noexcept {
        const __m128i shuf = _mm_set_epi8(
            12, 13, 14, 15, 8, 9, 10, 11, 4, 5, 6, 7, 0, 1, 2, 3);
        const __m128i abef_save = _mm_set_epi32(
            static_cast<int>(state[0]), static_cast<int>(state[1]),
            static_cast<int>(state[4]), static_cast<int>(state[5]));
        const __m128i cdgh_save = _mm_set_epi32(
            static_cast<int>(state[2]), static_cast<int>(state[3]),
            static_cast<int>(state[6]), static_cast<int>(state[7]));
        __m128i state0 = abef_save;
        __m128i state1 = cdgh_save;

        __m128i msg0 = _mm_shuffle_epi8(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(block + 0)), shuf);
        __m128i msg1 = _mm_shuffle_epi8(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(block + 16)), shuf);
        __m128i msg2 = _mm_shuffle_epi8(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(block + 32)), shuf);
        __m128i msg3 = _mm_shuffle_epi8(
            _mm_loadu_si128(reinterpret_cast<const __m128i*>(block + 48)), shuf);

#define SPLENDOR_SHA256_FOUR_ROUNDS(msg, round)                                                    \
    do {                                                                                           \
        __m128i tmp = _mm_add_epi32(                                                               \
            (msg), _mm_loadu_si128(reinterpret_cast<const __m128i*>(kRound.data() + (round))));    \
        state1 = _mm_sha256rnds2_epu32(state1, state0, tmp);                                       \
        tmp = _mm_shuffle_epi32(tmp, 0x0E);                                                        \
        state0 = _mm_sha256rnds2_epu32(state0, state1, tmp);                                       \
    } while (false)
#define SPLENDOR_SHA256_SCHEDULE(m0, m1, m2, m3)                                                   \
    do {                                                                                           \
        (m0) = _mm_sha256msg1_epu32((m0), (m1));                                                   \
        (m0) = _mm_add_epi32((m0), _mm_alignr_epi8((m3), (m2), 4));                                \
        (m0) = _mm_sha256msg2_epu32((m0), (m3));                                                   \
    } while (false)

        SPLENDOR_SHA256_FOUR_ROUNDS(msg0, 0);
        SPLENDOR_SHA256_FOUR_ROUNDS(msg1, 4);
        SPLENDOR_SHA256_FOUR_ROUNDS(msg2, 8);
        SPLENDOR_SHA256_FOUR_ROUNDS(msg3, 12);

        for (std::size_t round = 16; round < 64; round += 16) {
            SPLENDOR_SHA256_SCHEDULE(msg0, msg1, msg2, msg3);
            SPLENDOR_SHA256_FOUR_ROUNDS(msg0, round);
            SPLENDOR_SHA256_SCHEDULE(msg1, msg2, msg3, msg0);
            SPLENDOR_SHA256_FOUR_ROUNDS(msg1, round + 4);
            SPLENDOR_SHA256_SCHEDULE(msg2, msg3, msg0, msg1);
            SPLENDOR_SHA256_FOUR_ROUNDS(msg2, round + 8);
            SPLENDOR_SHA256_SCHEDULE(msg3, msg0, msg1, msg2);
            SPLENDOR_SHA256_FOUR_ROUNDS(msg3, round + 12);
        }
#undef SPLENDOR_SHA256_SCHEDULE
#undef SPLENDOR_SHA256_FOUR_ROUNDS

        state0 = _mm_add_epi32(state0, abef_save);
        state1 = _mm_add_epi32(state1, cdgh_save);

        alignas(16) std::uint32_t s0[4], s1[4];
        _mm_store_si128(reinterpret_cast<__m128i*>(s0), state0);
        _mm_store_si128(reinterpret_cast<__m128i*>(s1), state1);
        state[0] = s0[3];
        state[1] = s0[2];
        state[2] = s1[3];
        state[3] = s1[2];
        state[4] = s0[1];
        state[5] = s0[0];
        state[6] = s1[1];
        state[7] = s1[0];
    }
#elif defined(__AARCH64EL__) && defined(__ARM_FEATURE_CRYPTO)
    static void compress_arm(Digest& state, const unsigned char* block) noexcept {
        uint32x4_t s0 = vld1q_u32(state.data());
        uint32x4_t s1 = vld1q_u32(state.data() + 4);
        const uint32x4_t s0_save = s0;
        const uint32x4_t s1_save = s1;

        uint32x4_t m0 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 0)));
        uint32x4_t m1 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 16)));
        uint32x4_t m2 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 32)));
        uint32x4_t m3 = vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(block + 48)));

        const auto four_rounds = [&](const uint32x4_t msg, const std::size_t round) {
            const uint32x4_t wk = vaddq_u32(msg, vld1q_u32(kRound.data() + round));
            const uint32x4_t prev = s0;
            s0 = vsha256hq_u32(s0, s1, wk);
            s1 = vsha256h2q_u32(s1, prev, wk);
        };
        const auto schedule = [](uint32x4_t& a, uint32x4_t b, uint32x4_t c, uint32x4_t d) {
            a = vsha256su1q_u32(vsha256su0q_u32(a, b), c, d);
        };

        four_rounds(m0, 0);
        four_rounds(m1, 4);
        four_rounds(m2, 8);
        four_rounds(m3, 12);
        for (std::size_t round = 16; round < 64; round += 16) {
            schedule(m0, m1, m2, m3);
            four_rounds(m0, round);
            schedule(m1, m2, m3, m0);
            four_rounds(m1, round + 4);
            schedule(m2, m3, m0, m1);
            four_rounds(m2, round + 8);
            schedule(m3, m0, m1, m2);
            four_rounds(m3, round + 12);
        }

        vst1q_u32(state.data(), vaddq_u32(s0, s0_save));
        vst1q_u32(state.data() + 4, vaddq_u32(s1, s1_save));
    }
#endif

    static void compress_scalar(Digest& state, const unsigned char* block) noexcept {
        std::array<std::uint32_t, 64> w;
        for (std::size_t index = 0; index < 16; ++index) {
            const unsigned char* word = block + 4 * index;
            w[index] = (std::uint32_t{word[0]} << 24U) | (std::uint32_t{word[1]} << 16U)
                | (std::uint32_t{word[2]} << 8U) | std::uint32_t{word[3]};
        }
        for (std::size_t index = 16; index < 64; ++index) {
            const std::uint32_t s0 = std::rotr(w[index - 15], 7) ^ std::rotr(w[index - 15], 18)
                ^ (w[index - 15] >> 3U);
            const std::uint32_t s1 = std::rotr(w[index - 2], 17) ^ std::rotr(w[index - 2], 19)
                ^ (w[index - 2] >> 10U);
            w[index] = w[index - 16] + s0 + w[index - 7] + s1;
        }
        std::uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
        std::uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
        for (std::size_t index = 0; index < 64; ++index) {
            const std::uint32_t t1 = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25))
                + ((e & f) ^ (~e & g)) + kRound[index] + w[index];
            const std::uint32_t t2 = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22))
                + ((a & b) ^ (a & c) ^ (b & c));
            h = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        state[0] += a;
        state[1] += b;
        state[2] += c;
        state[3] += d;
        state[4] += e;
        state[5] += f;
        state[6] += g;
        state[7] += h;
    }

    // The final block or two: the `remaining` trailing bytes, the 0x80 terminator and the
    // big-endian bit length of the whole `length`-byte message.
    static Digest pad(
        Digest state, const unsigned char* tail_bytes, const std::size_t remaining,
        const std::uint64_t length) noexcept {
        std::array<unsigned char, 2 * kBlockSize> tail{};
        if (remaining != 0) std::memcpy(tail.data(), tail_bytes, remaining);
        tail[remaining] = 0x80;
        const std::size_t size = remaining + 9 <= kBlockSize ? kBlockSize : 2 * kBlockSize;
        const std::uint64_t bits = length * 8U;
        for (std::size_t index = 0; index < 8; ++index) {
            tail[size - 1 - index] = static_cast<unsigned char>(bits >> (8U * index));
        }
        for (std::size_t block = 0; block < size; block += kBlockSize) {
            compress(state, tail.data() + block);
        }
        return state;
    }

    static constexpr std::array<std::uint32_t, 64> kRound{
        0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U,
        0x923f82a4U, 0xab1c5ed5U, 0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U,
        0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U, 0xe49b69c1U, 0xefbe4786U,
        0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
        0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U,
        0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U,
        0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U, 0xa2bfe8a1U, 0xa81a664bU,
        0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
        0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU,
        0x5b9cca4fU, 0x682e6ff3U, 0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
        0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U};

    Digest state_ = kInitial;
    std::array<unsigned char, kBlockSize> buffer_{};
    std::size_t buffered_{};
    std::uint64_t length_{};
};

}  // namespace splendor
