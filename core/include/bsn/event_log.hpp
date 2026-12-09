#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "bsn/protocol.hpp"

namespace bsn {

/// One sensor state transition.
struct LogRecord {
  std::uint32_t uptime_s;
  SensorState from;
  SensorState to;
  std::uint16_t ppm;
};

/// Fixed ring of the latest 64 transitions. Serialized oldest first, 8 bytes per record:
/// uptime_s:u32, from:u8, to:u8, ppm:u16 (little-endian).
class EventLog {
 public:
  static constexpr std::size_t kCapacity = 64;
  static constexpr std::size_t kRecordSize = 8;
  static constexpr std::size_t kMaxBytes = kCapacity * kRecordSize;

  /// Appends a record, overwriting the oldest one when full.
  void append(const LogRecord& r) noexcept;
  std::size_t size() const noexcept { return count_; }
  /// Record `i`, 0 = oldest. Precondition: i < size().
  LogRecord at(std::size_t i) const noexcept;
  /// Writes size() * 8 bytes, oldest first. Returns the byte count, or 0 if `cap` is too small.
  std::size_t serialize(std::uint8_t* out, std::size_t cap) const noexcept;
  void clear() noexcept;

 private:
  std::array<LogRecord, kCapacity> records_{};
  std::size_t head_ = 0;  // index of the oldest record
  std::size_t count_ = 0;
};

/// Decodes record `i` of a serialized log (8 bytes each). False if out of range or a state code
/// is invalid.
bool parse_log_record(const std::uint8_t* data, std::size_t len, std::size_t i, LogRecord& out) noexcept;

}  // namespace bsn
