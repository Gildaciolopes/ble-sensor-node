#include "support/fault_link.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <tuple>
#include <vector>

namespace {

using bsn_test::FakeClock;
using bsn_test::FaultConfig;
using bsn_test::FaultyLink;

struct Delivery {
  std::uint32_t time;
  bool to_b;
  std::vector<std::uint8_t> bytes;
  bool operator==(const Delivery& o) const {
    return std::tie(time, to_b, bytes) == std::tie(o.time, o.to_b, o.bytes);
  }
};

/// Writes `count` packets (first byte = index) from A (and optionally B), then steps 1 ms until
/// `until_ms`.
std::vector<Delivery> run(FaultyLink& link, FakeClock& clock, int count, std::uint32_t until_ms,
                          bool also_from_b = false) {
  std::vector<Delivery> log;
  for (int i = 0; i < count; ++i) {
    const std::uint8_t pkt[4] = {static_cast<std::uint8_t>(i), 0x55, 0xAA, 0x0F};
    link.side_a().write(pkt, sizeof pkt);
    if (also_from_b) {
      const std::uint8_t back[2] = {static_cast<std::uint8_t>(i), 0x77};
      link.side_b().write(back, sizeof back);
    }
  }
  while (clock.now_ms() <= until_ms) {
    link.deliver(
        [&](const std::uint8_t* d, std::size_t n) {
          log.push_back({clock.now_ms(), false, std::vector<std::uint8_t>(d, d + n)});
        },
        [&](const std::uint8_t* d, std::size_t n) {
          log.push_back({clock.now_ms(), true, std::vector<std::uint8_t>(d, d + n)});
        });
    clock.advance(1);
  }
  return log;
}

TEST(FaultLink, NoFaultsDeliversInOrderAfterDelay) {
  FakeClock clock;
  FaultConfig cfg;
  cfg.delay_ms = 10;
  FaultyLink link(1, clock, cfg, cfg);
  const auto log = run(link, clock, 8, 50);
  ASSERT_EQ(log.size(), 8U);
  for (std::size_t i = 0; i < log.size(); ++i) {
    EXPECT_EQ(log[i].bytes[0], i);
    EXPECT_EQ(log[i].time, 10U);
    EXPECT_TRUE(log[i].to_b);
  }
  EXPECT_EQ(link.stats_a_to_b().sent, 8U);
  EXPECT_EQ(link.stats_a_to_b().delivered, 8U);
  EXPECT_EQ(link.stats_a_to_b().dropped, 0U);
  EXPECT_EQ(link.stats_b_to_a().sent, 0U);
}

TEST(FaultLink, DelayRespected) {
  FakeClock clock;
  FaultConfig cfg;
  cfg.delay_ms = 25;
  FaultyLink link(1, clock, cfg, cfg);
  const std::uint8_t pkt[1] = {1};
  link.side_a().write(pkt, 1);
  int got = 0;
  const auto count = [&](const std::uint8_t*, std::size_t) { ++got; };
  clock.set(24);
  link.deliver(count, count);
  EXPECT_EQ(got, 0);
  clock.set(25);
  link.deliver(count, count);
  EXPECT_EQ(got, 1);
  link.deliver(count, count);
  EXPECT_EQ(got, 1);
}

TEST(FaultLink, DropAll) {
  FakeClock clock;
  FaultConfig cfg;
  cfg.drop_ppm = 1'000'000;
  FaultyLink link(2, clock, cfg, cfg);
  const auto log = run(link, clock, 10, 100);
  EXPECT_TRUE(log.empty());
  EXPECT_EQ(link.stats_a_to_b().sent, 10U);
  EXPECT_EQ(link.stats_a_to_b().dropped, 10U);
  EXPECT_EQ(link.stats_a_to_b().delivered, 0U);
}

TEST(FaultLink, DuplicateDeliversTwice) {
  FakeClock clock;
  FaultConfig cfg;
  cfg.duplicate_ppm = 1'000'000;
  FaultyLink link(3, clock, cfg, cfg);
  const auto log = run(link, clock, 5, 100);
  ASSERT_EQ(log.size(), 10U);
  for (int i = 0; i < 5; ++i) {
    int copies = 0;
    for (const auto& d : log) {
      if (d.bytes[0] == i) {
        ++copies;
        EXPECT_EQ(d.bytes[1], 0x55);
      }
    }
    EXPECT_EQ(copies, 2);
  }
  EXPECT_EQ(link.stats_a_to_b().duplicated, 5U);
  EXPECT_EQ(link.stats_a_to_b().delivered, 10U);
}

TEST(FaultLink, CorruptFlipsExactlyOneBit) {
  FakeClock clock;
  FaultConfig cfg;
  cfg.corrupt_ppm = 1'000'000;
  FaultyLink link(4, clock, cfg, cfg);
  const auto log = run(link, clock, 20, 100);
  ASSERT_EQ(log.size(), 20U);
  for (std::size_t i = 0; i < log.size(); ++i) {
    const std::uint8_t orig[4] = {static_cast<std::uint8_t>(i), 0x55, 0xAA, 0x0F};
    int diff = 0;
    for (std::size_t b = 0; b < 4; ++b) {
      unsigned x = static_cast<unsigned>(orig[b] ^ log[i].bytes[b]);
      while (x != 0) {
        diff += static_cast<int>(x & 1U);
        x >>= 1U;
      }
    }
    EXPECT_EQ(diff, 1) << "packet " << i;
  }
  EXPECT_EQ(link.stats_a_to_b().corrupted, 20U);
}

TEST(FaultLink, ReorderLetsLaterPacketsOvertakeAndLosesNone) {
  FakeClock clock;
  FaultConfig cfg;
  cfg.reorder_ppm = 1'000'000;
  FaultyLink link(5, clock, cfg, cfg);
  const auto log = run(link, clock, 30, 200);
  ASSERT_EQ(log.size(), 30U);
  bool out_of_order = false;
  std::vector<bool> seen(30, false);
  for (std::size_t i = 0; i < log.size(); ++i) {
    seen[log[i].bytes[0]] = true;
    if (i > 0 && log[i].bytes[0] < log[i - 1].bytes[0]) {
      out_of_order = true;
    }
    EXPECT_GE(log[i].time, 20U);  // base delay 10 + at least 1 x delay
    EXPECT_LE(log[i].time, 40U);  // base delay 10 + at most 3 x delay
  }
  for (const bool s : seen) {
    EXPECT_TRUE(s);
  }
  EXPECT_TRUE(out_of_order);
  EXPECT_EQ(link.stats_a_to_b().reordered, 30U);
}

TEST(FaultLink, DirectionsAreIndependent) {
  FakeClock clock;
  FaultConfig drop;
  drop.drop_ppm = 1'000'000;
  FaultConfig clean;
  FaultyLink link(6, clock, drop, clean);
  const auto log = run(link, clock, 4, 50, true);
  ASSERT_EQ(log.size(), 4U);
  for (const auto& d : log) {
    EXPECT_FALSE(d.to_b);  // only B -> A traffic survives
    EXPECT_EQ(d.bytes.size(), 2U);
  }
  EXPECT_EQ(link.stats_a_to_b().dropped, 4U);
  EXPECT_EQ(link.stats_b_to_a().delivered, 4U);
}

std::vector<Delivery> mixed_run(std::uint64_t seed) {
  FakeClock clock;
  FaultConfig cfg;
  cfg.drop_ppm = 200'000;
  cfg.duplicate_ppm = 200'000;
  cfg.reorder_ppm = 300'000;
  cfg.corrupt_ppm = 300'000;
  FaultyLink link(seed, clock, cfg, cfg);
  return run(link, clock, 60, 300, true);
}

TEST(FaultLink, SameSeedSameLogDifferentSeedDiffers) {
  const auto a = mixed_run(42);
  const auto b = mixed_run(42);
  const auto c = mixed_run(43);
  EXPECT_FALSE(a.empty());
  EXPECT_EQ(a, b);
  EXPECT_NE(a, c);
}

}  // namespace
