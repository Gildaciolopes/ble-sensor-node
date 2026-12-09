#include "bsn/event_log.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <vector>

namespace {

using bsn::EventLog;
using bsn::LogRecord;
using bsn::SensorState;

LogRecord rec(std::uint32_t t) {
  return LogRecord{t, SensorState::Monitoring, SensorState::Alarm, static_cast<std::uint16_t>(t + 100U)};
}

TEST(EventLog, StartsEmptyAndSerializesNothing) {
  EventLog log;
  EXPECT_EQ(log.size(), 0U);
  EXPECT_EQ(log.serialize(nullptr, 0), 0U);
}

TEST(EventLog, SerializesLittleEndianRecord) {
  EventLog log;
  log.append(LogRecord{0x01020304U, SensorState::Venting, SensorState::Cooldown, 0x0A0BU});
  std::array<std::uint8_t, 8> out{};
  ASSERT_EQ(log.serialize(out.data(), out.size()), 8U);
  const std::array<std::uint8_t, 8> expected{0x04, 0x03, 0x02, 0x01, 0x03, 0x04, 0x0B, 0x0A};
  EXPECT_EQ(out, expected);
}

TEST(EventLog, KeepsOrderBeforeWrap) {
  EventLog log;
  for (std::uint32_t t = 0; t < 10; ++t) {
    log.append(rec(t));
  }
  ASSERT_EQ(log.size(), 10U);
  for (std::size_t i = 0; i < 10; ++i) {
    EXPECT_EQ(log.at(i).uptime_s, i);
  }
}

TEST(EventLog, WrapKeepsLatest64OldestFirst) {
  EventLog log;
  for (std::uint32_t t = 0; t < 100; ++t) {
    log.append(rec(t));
  }
  ASSERT_EQ(log.size(), EventLog::kCapacity);
  EXPECT_EQ(log.at(0).uptime_s, 36U);
  EXPECT_EQ(log.at(63).uptime_s, 99U);
  std::vector<std::uint8_t> out(EventLog::kMaxBytes);
  ASSERT_EQ(log.serialize(out.data(), out.size()), EventLog::kMaxBytes);
  EXPECT_EQ(out[0], 36U);
  EXPECT_EQ(out[63 * 8], 99U);
}

TEST(EventLog, CapacityTooSmallWritesNothing) {
  EventLog log;
  log.append(rec(1));
  log.append(rec(2));
  std::array<std::uint8_t, 15> out{};
  out.fill(0xEE);
  EXPECT_EQ(log.serialize(out.data(), out.size()), 0U);
  for (const auto b : out) {
    EXPECT_EQ(b, 0xEE);
  }
}

TEST(EventLog, ClearEmpties) {
  EventLog log;
  for (std::uint32_t t = 0; t < 70; ++t) {
    log.append(rec(t));
  }
  log.clear();
  EXPECT_EQ(log.size(), 0U);
  log.append(rec(5));
  EXPECT_EQ(log.at(0).uptime_s, 5U);
}

TEST(EventLog, ParseRoundTripsWithSerialize) {
  EventLog log;
  for (std::uint32_t t = 0; t < 70; ++t) {
    log.append(LogRecord{t * 1000U + 0x01020304U, static_cast<SensorState>(t % 5U),
                         static_cast<SensorState>((t + 1U) % 5U), static_cast<std::uint16_t>(t * 1000U)});
  }
  std::array<std::uint8_t, EventLog::kMaxBytes> bytes{};
  const std::size_t n = log.serialize(bytes.data(), bytes.size());
  ASSERT_EQ(n, EventLog::kMaxBytes);
  for (std::size_t i = 0; i < log.size(); ++i) {
    LogRecord out{};
    ASSERT_TRUE(bsn::parse_log_record(bytes.data(), n, i, out));
    const LogRecord want = log.at(i);
    EXPECT_EQ(out.uptime_s, want.uptime_s);
    EXPECT_EQ(out.from, want.from);
    EXPECT_EQ(out.to, want.to);
    EXPECT_EQ(out.ppm, want.ppm);
  }
}

TEST(EventLog, ParseRejectsOutOfRangeAndBadStateCodes) {
  EventLog log;
  log.append(rec(1));
  log.append(rec(2));
  std::array<std::uint8_t, 16> bytes{};
  ASSERT_EQ(log.serialize(bytes.data(), bytes.size()), 16U);
  LogRecord out{};
  EXPECT_TRUE(bsn::parse_log_record(bytes.data(), 16, 1, out));
  EXPECT_FALSE(bsn::parse_log_record(bytes.data(), 16, 2, out));
  EXPECT_FALSE(bsn::parse_log_record(bytes.data(), 15, 1, out));  // partial trailing record
  EXPECT_FALSE(bsn::parse_log_record(bytes.data(), 0, 0, out));
  EXPECT_FALSE(bsn::parse_log_record(nullptr, 16, 0, out));
  auto bad_from = bytes;
  bad_from[4] = 5;
  EXPECT_FALSE(bsn::parse_log_record(bad_from.data(), 16, 0, out));
  auto bad_to = bytes;
  bad_to[8 + 5] = 0xFF;
  EXPECT_FALSE(bsn::parse_log_record(bad_to.data(), 16, 1, out));
  EXPECT_TRUE(bsn::parse_log_record(bad_to.data(), 16, 0, out));
}

}  // namespace
