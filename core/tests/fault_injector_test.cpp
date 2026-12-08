// FaultInjector: each fault alone, determinism and rough rates (spec 005 T001).
#include "bsn/fault_injector.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>

namespace {

using bsn::FaultDecision;
using bsn::FaultInjector;

constexpr std::uint32_t kAlways = 1'000'000U;

TEST(FaultInjector, DropAlone) {
  FaultInjector f;
  f.configure({kAlways, 0, 0}, 1);
  for (int i = 0; i < 100; ++i) {
    const FaultDecision d = f.decide(20);
    EXPECT_TRUE(d.drop);
    EXPECT_FALSE(d.corrupt);
    EXPECT_FALSE(d.duplicate);
  }
  EXPECT_EQ(f.stats().dropped, 100U);
  EXPECT_EQ(f.stats().corrupted, 0U);
  EXPECT_EQ(f.stats().duplicated, 0U);
}

TEST(FaultInjector, CorruptAloneFlipsOneBitInRange) {
  FaultInjector f;
  f.configure({0, kAlways, 0}, 2);
  for (int i = 0; i < 100; ++i) {
    const FaultDecision d = f.decide(20);
    EXPECT_FALSE(d.drop);
    EXPECT_TRUE(d.corrupt);
    EXPECT_LT(d.bit_index, 160U);
    EXPECT_FALSE(d.duplicate);
  }
  EXPECT_EQ(f.stats().corrupted, 100U);
}

TEST(FaultInjector, CorruptNeedsAtLeastOneByte) {
  FaultInjector f;
  f.configure({0, kAlways, 0}, 2);
  EXPECT_FALSE(f.decide(0).corrupt);
  EXPECT_EQ(f.stats().corrupted, 0U);
}

TEST(FaultInjector, DuplicateAlone) {
  FaultInjector f;
  f.configure({0, 0, kAlways}, 3);
  for (int i = 0; i < 100; ++i) {
    const FaultDecision d = f.decide(20);
    EXPECT_FALSE(d.drop);
    EXPECT_FALSE(d.corrupt);
    EXPECT_TRUE(d.duplicate);
  }
  EXPECT_EQ(f.stats().duplicated, 100U);
}

TEST(FaultInjector, ZeroPpmNeverFaults) {
  FaultInjector f;
  f.configure({0, 0, 0}, 4);
  for (int i = 0; i < 10'000; ++i) {
    const FaultDecision d = f.decide(20);
    EXPECT_FALSE(d.drop || d.corrupt || d.duplicate);
  }
  EXPECT_EQ(f.stats().dropped + f.stats().corrupted + f.stats().duplicated, 0U);
}

TEST(FaultInjector, SameSeedSameDecisions) {
  FaultInjector a;
  FaultInjector b;
  a.configure({200'000, 300'000, 400'000}, 77);
  b.configure({200'000, 300'000, 400'000}, 77);
  for (int i = 0; i < 1'000; ++i) {
    const std::size_t len = static_cast<std::size_t>(1 + i % 40);
    const FaultDecision x = a.decide(len);
    const FaultDecision y = b.decide(len);
    EXPECT_EQ(x.drop, y.drop);
    EXPECT_EQ(x.corrupt, y.corrupt);
    EXPECT_EQ(x.bit_index, y.bit_index);
    EXPECT_EQ(x.duplicate, y.duplicate);
  }
  // Reconfiguring restarts the sequence and clears the stats.
  a.configure({200'000, 300'000, 400'000}, 77);
  EXPECT_EQ(a.stats().dropped, 0U);
  FaultInjector c;
  c.configure({200'000, 300'000, 400'000}, 77);
  for (int i = 0; i < 50; ++i) {
    const FaultDecision x = a.decide(10);
    const FaultDecision y = c.decide(10);
    EXPECT_EQ(x.drop, y.drop);
    EXPECT_EQ(x.bit_index, y.bit_index);
  }
}

TEST(FaultInjector, DifferentSeedsDiffer) {
  FaultInjector a;
  FaultInjector b;
  a.configure({500'000, 0, 0}, 1);
  b.configure({500'000, 0, 0}, 2);
  int differing = 0;
  for (int i = 0; i < 200; ++i) differing += a.decide(10).drop != b.decide(10).drop ? 1 : 0;
  EXPECT_GT(differing, 0);
}

TEST(FaultInjector, RoughRateAt30Percent) {
  FaultInjector f;
  f.configure({300'000, 300'000, 300'000}, 12345);
  constexpr int kN = 10'000;
  for (int i = 0; i < kN; ++i) f.decide(20);
  // drop: 30% of all; corrupt and duplicate: 30% of the 70% not dropped.
  EXPECT_NEAR(static_cast<double>(f.stats().dropped) / kN, 0.30, 0.03);
  EXPECT_NEAR(static_cast<double>(f.stats().corrupted) / kN, 0.21, 0.03);
  EXPECT_NEAR(static_cast<double>(f.stats().duplicated) / kN, 0.21, 0.03);
}

TEST(FaultInjector, OutOfRangeSettingsAreClamped) {
  FaultInjector f;
  f.configure({4'000'000'000U, 0, 0}, 1);
  EXPECT_EQ(f.settings().drop_ppm, kAlways);
}

}  // namespace
