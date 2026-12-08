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

}  // namespace
