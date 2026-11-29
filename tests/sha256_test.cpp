#include "splendor/sha256.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <string>
#include <string_view>

namespace {

using splendor::Sha256;

std::string hex_of(const std::string_view message) { return Sha256::hex(Sha256::digest(message)); }

// FIPS 180-4 / NIST CAVS known answers, including the one- and two-block padding edges.
TEST(Sha256, MatchesKnownAnswers) {
    EXPECT_EQ(hex_of(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    EXPECT_EQ(hex_of("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    EXPECT_EQ(hex_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    EXPECT_EQ(hex_of(std::string(55, 'a')),
              "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    EXPECT_EQ(hex_of(std::string(56, 'a')),
              "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
    EXPECT_EQ(hex_of(std::string(64, 'a')),
              "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
    EXPECT_EQ(hex_of(std::string(1'000'000, 'a')),
              "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
}

// Streaming any split of a message gives the one-shot digest, and so does resuming from
// the cached state of its first block.
TEST(Sha256, StreamingAndResumedDigestsAgree) {
    std::string message;
    for (std::size_t index = 0; index < 300; ++index) message.push_back(static_cast<char>(index * 7));
    const Sha256::Digest whole = Sha256::digest(message);
    for (const std::size_t split : {0U, 1U, 63U, 64U, 65U, 128U, 299U, 300U}) {
        Sha256 hash;
        hash.update(std::string_view(message).substr(0, split));
        hash.update(std::string_view(message).substr(split));
        EXPECT_EQ(hash.finish(), whole) << split;
    }
    Sha256::Digest first = Sha256::kInitial;
    Sha256::compress(first, reinterpret_cast<const unsigned char*>(message.data()));
    EXPECT_EQ(Sha256::finish(first, message, Sha256::kBlockSize), whole);
}

}  // namespace
