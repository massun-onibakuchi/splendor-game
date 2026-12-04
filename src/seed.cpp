#include "splendor/seed.hpp"

#include "splendor/contracts.hpp"
#include "splendor/json.hpp"
#include "splendor/sha256.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace splendor {
namespace {

// RFC 8785 string bytes of a seed domain; a domain may carry no control character beyond
// those with short escapes.
void append_domain(std::string& out, const std::string_view domain) {
    if (std::any_of(domain.begin(), domain.end(), [](const char ch) {
            const auto byte = static_cast<unsigned char>(ch);
            return byte < 0x20 && ch != '\b' && ch != '\f' && ch != '\n' && ch != '\r' && ch != '\t';
        })) {
        throw std::invalid_argument("seed domain contains a control character");
    }
    append_quoted(out, domain);
}

// A decimal string needs no escaping.
void append_quoted_decimal(std::string& out, const std::uint64_t value) {
    std::array<char, std::numeric_limits<std::uint64_t>::digits10 + 1> digits;
    const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), value);
    out.push_back('"');
    out.append(digits.data(), result.ptr);
    out.push_back('"');
}

// The fixed opening of every preimage: the contract (the configured domain-separation
// tag, which needs no escaping), then the coordinate list.
constexpr std::string_view kPreimageOpen = "{\"contract\":\"";
constexpr std::string_view kPreimageClose = "\",\"coordinates\":[";
constexpr auto kPreimagePrefixBytes = [] {
    std::array<char, kPreimageOpen.size() + kSeedContract.size() + kPreimageClose.size()> bytes{};
    auto out = std::copy(kPreimageOpen.begin(), kPreimageOpen.end(), bytes.begin());
    out = std::copy(kSeedContract.begin(), kSeedContract.end(), out);
    std::copy(kPreimageClose.begin(), kPreimageClose.end(), out);
    return bytes;
}();
constexpr std::string_view kPreimagePrefix(kPreimagePrefixBytes.data(), kPreimagePrefixBytes.size());

// The RFC 8785 bytes of the seed-derivation object, written over `out`.
void write_seed_preimage(
    std::string& out,
    const std::uint64_t root,
    const std::string_view domain,
    const std::span<const std::uint64_t> coordinates) {
    out.assign(kPreimagePrefix);
    for (std::size_t index = 0; index < coordinates.size(); ++index) {
        if (index != 0) out.push_back(',');
        append_quoted_decimal(out, coordinates[index]);
    }
    out += "],\"domain\":";
    append_domain(out, domain);
    out += ",\"root\":";
    append_quoted_decimal(out, root);
    out.push_back('}');
}

// Fast stack formatter for common unescaped domains and short coordinate lists.
// Returns 0 if the domain needs escaping or the preimage exceeds `capacity`.
std::size_t format_fast_preimage(
    char* const out,
    const std::size_t capacity,
    const std::uint64_t root,
    const std::string_view domain,
    const std::span<const std::uint64_t> coordinates) noexcept {
    // Upper bound: prefix + 23*coords + 12 + domain + 10 + 22 + 1.
    if (coordinates.size() > 4 || domain.size() > 64) return 0;
    for (const char ch : domain) {
        const auto byte = static_cast<unsigned char>(ch);
        if (byte < 0x20 || ch == '"' || ch == '\\') return 0;
    }
    char* ptr = out;
    std::memcpy(ptr, kPreimagePrefix.data(), kPreimagePrefix.size());
    ptr += kPreimagePrefix.size();
    for (std::size_t index = 0; index < coordinates.size(); ++index) {
        if (index != 0) *ptr++ = ',';
        *ptr++ = '"';
        ptr = std::to_chars(ptr, out + capacity, coordinates[index]).ptr;
        *ptr++ = '"';
    }
    constexpr std::string_view kMid = "],\"domain\":\"";
    std::memcpy(ptr, kMid.data(), kMid.size());
    ptr += kMid.size();
    std::memcpy(ptr, domain.data(), domain.size());
    ptr += domain.size();
    constexpr std::string_view kRoot = "\",\"root\":\"";
    std::memcpy(ptr, kRoot.data(), kRoot.size());
    ptr += kRoot.size();
    ptr = std::to_chars(ptr, out + capacity, root).ptr;
    *ptr++ = '"';
    *ptr++ = '}';
    return static_cast<std::size_t>(ptr - out);
}

// The shortest preimage -- no coordinates, a one-byte domain, root 0 -- still fills the
// first block, and the bytes completing it fit one word.
static_assert(
    kPreimagePrefix.size() + std::string_view("],\"domain\":\"x\",\"root\":\"0\"}").size()
    >= Sha256::kBlockSize);
static_assert(kPreimagePrefix.size() < Sha256::kBlockSize
              && Sha256::kBlockSize - kPreimagePrefix.size() <= sizeof(std::uint64_t));

// The SHA-256 state after a preimage's first block, keyed by the bytes that complete the
// block. Bulk derivations repeat their leading coordinate (an epoch, a ply) or carry none,
// so most compress one block fewer. One cache per thread; an entry holds its whole key, so
// a collision only recomputes.
class FirstBlockStates {
public:
    const Sha256::Digest& of(const std::string_view preimage) {
        std::uint64_t key = 0;
        std::memcpy(&key, preimage.data() + kPreimagePrefix.size(), kTailSize);
        Entry& entry = entries_[(key * 0x9e3779b97f4a7c15ULL) >> (64 - kIndexBits)];
        if (!entry.filled || entry.key != key) {
            entry.key = key;
            entry.filled = true;
            entry.state = Sha256::kInitial;
            Sha256::compress(entry.state, reinterpret_cast<const unsigned char*>(preimage.data()));
        }
        return entry.state;
    }

private:
    static constexpr std::size_t kTailSize = Sha256::kBlockSize - kPreimagePrefix.size();
    static constexpr unsigned kIndexBits = 8;
    struct Entry {
        std::uint64_t key{};
        bool filled{};
        Sha256::Digest state{};
    };
    std::array<Entry, std::size_t{1} << kIndexBits> entries_{};
};

}  // namespace

std::uint64_t derive64(
    const std::uint64_t root,
    const std::string_view domain,
    const std::span<const std::uint64_t> coordinates) {
    if (domain.empty()) throw std::invalid_argument("seed domain must be nonempty");
    thread_local FirstBlockStates first_blocks;
    char stack[256];
    std::string_view view;
    if (const std::size_t length = format_fast_preimage(stack, sizeof(stack), root, domain, coordinates)) {
        view = {stack, length};
    } else {
        thread_local std::string preimage;
        write_seed_preimage(preimage, root, domain, coordinates);
        view = preimage;
    }
    const Sha256::Digest digest =
        Sha256::finish(first_blocks.of(view), view, Sha256::kBlockSize);
    return (std::uint64_t{digest[0]} << 32U) | digest[1];
}

double u01(const std::uint64_t value) noexcept {
    const std::uint64_t r = value >> 12U;
    return std::ldexp(static_cast<double>(r) + 0.5, -52);
}

std::uint64_t random_counter(
    const std::uint64_t event_seed,
    const std::uint64_t draw_ordinal) {
    const std::array coordinates{draw_ordinal};
    return derive64(event_seed, "random", coordinates);
}

}  // namespace splendor
