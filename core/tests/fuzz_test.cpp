// Fixed-seed stream fuzz (spec SC-002, research R6): valid frames mixed with corrupted and
// truncated frames and garbage, fed in random piece sizes. Every intact frame must come out, in
// order, and no damaged frame may be delivered.
#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "bsn/frame.hpp"
#include "bsn/parser.hpp"
#include "bsn/protocol.hpp"
#include "test_util.hpp"

namespace {

using bsn_test::CollectingSink;
using bsn_test::SplitMix64;

constexpr std::array<std::uint8_t, 9> kTypes{0x01, 0x02, 0x10, 0x11, 0x12, 0x13, 0x20, 0x7E, 0x7F};

struct FuzzResult {
  std::size_t total_frames = 0;
  std::size_t damaged = 0;
  std::size_t garbage_prefixed = 0;
  std::vector<CollectingSink::Frame> expected;
  std::vector<CollectingSink::Frame> delivered;
  bsn::ParserStats stats;
};

FuzzResult run_fuzz(std::uint64_t seed, std::size_t frame_count) {
  SplitMix64 rng(seed);
  FuzzResult r;
  std::vector<std::uint8_t> stream;

  for (std::size_t i = 0; i < frame_count; ++i) {
    // Mostly small payloads, sometimes up to the maximum.
    const std::size_t len = rng.below(10) == 0 ? rng.below(bsn::kMaxPayload + 1) : rng.below(65);
    std::vector<std::uint8_t> payload(len);
    for (auto& b : payload) {
      b = static_cast<std::uint8_t>(rng.below(256));
    }
    const std::uint8_t type = kTypes[rng.below(kTypes.size())];
    const auto seq = static_cast<std::uint8_t>(i & 0xFFU);

    std::array<std::uint8_t, bsn::kMaxFrameSize> frame{};
    const auto enc = bsn::encode_frame(type, seq, payload.data(), len, frame.data(), frame.size());
    EXPECT_EQ(enc.status, bsn::EncodeStatus::Ok);
    std::vector<std::uint8_t> bytes(frame.begin(), frame.begin() + static_cast<std::ptrdiff_t>(enc.size));

    const std::uint64_t roll = rng.below(100);
    if (roll < 13) {
      // Flip one bit outside SOF: CRC-16 detects every single-bit error.
      const std::size_t pos = 1 + rng.below(bytes.size() - 1);
      bytes[pos] = static_cast<std::uint8_t>(bytes[pos] ^ (1U << rng.below(8)));
      ++r.damaged;
    } else if (roll < 25) {
      // Truncate: keep 1..size-1 bytes.
      bytes.resize(1 + rng.below(bytes.size() - 1));
      ++r.damaged;
    } else {
      if (roll < 35) {
        // Intact frame preceded by garbage that includes stray SOF bytes.
        const std::size_t n = 1 + rng.below(32);
        for (std::size_t k = 0; k < n; ++k) {
          stream.push_back(rng.below(4) == 0 ? bsn::kSof : static_cast<std::uint8_t>(rng.below(256)));
        }
        ++r.garbage_prefixed;
      }
      r.expected.push_back({type, seq, payload});
    }
    stream.insert(stream.end(), bytes.begin(), bytes.end());
    ++r.total_frames;
  }

  bsn::FrameParser parser;
  CollectingSink sink;
  std::size_t pos = 0;
  while (pos < stream.size()) {
    std::size_t piece = 1 + rng.below(64);
    if (piece > stream.size() - pos) {
      piece = stream.size() - pos;
    }
    parser.feed(stream.data() + pos, piece, sink);
    pos += piece;
  }
  r.delivered = std::move(sink.frames);
  r.stats = parser.stats();
  return r;
}

bool same(const CollectingSink::Frame& a, const CollectingSink::Frame& b) {
  return a.type == b.type && a.seq == b.seq && a.payload == b.payload;
}

constexpr std::uint64_t kSeed = 0xB5E5'0001'F1A9'C0DEULL;
constexpr std::size_t kFrames = 10'000;

TEST(Fuzz, DeliversExactlyTheIntactFramesInOrder) {
  const FuzzResult r = run_fuzz(kSeed, kFrames);

  ASSERT_EQ(r.total_frames, kFrames);
  // SC-002: at least 20% of the frames are damaged.
  EXPECT_GE(r.damaged * 5, kFrames);
  EXPECT_GT(r.garbage_prefixed, 0U);

  ASSERT_EQ(r.delivered.size(), r.expected.size());
  for (std::size_t i = 0; i < r.expected.size(); ++i) {
    ASSERT_TRUE(same(r.delivered[i], r.expected[i])) << "frame " << i;
  }
  EXPECT_EQ(r.stats.frames, r.expected.size());
  EXPECT_GT(r.stats.bad_crc, 0U);
  EXPECT_GT(r.stats.bytes_discarded, 0U);
}

TEST(Fuzz, SameSeedGivesIdenticalResults) {
  const FuzzResult a = run_fuzz(kSeed, 2'000);
  const FuzzResult b = run_fuzz(kSeed, 2'000);
  EXPECT_EQ(a.stats.frames, b.stats.frames);
  EXPECT_EQ(a.stats.bytes_discarded, b.stats.bytes_discarded);
  EXPECT_EQ(a.stats.bad_version, b.stats.bad_version);
  EXPECT_EQ(a.stats.bad_length, b.stats.bad_length);
  EXPECT_EQ(a.stats.bad_crc, b.stats.bad_crc);
  ASSERT_EQ(a.delivered.size(), b.delivered.size());
  for (std::size_t i = 0; i < a.delivered.size(); ++i) {
    ASSERT_TRUE(same(a.delivered[i], b.delivered[i]));
  }
}

}  // namespace
