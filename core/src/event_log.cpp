#include "bsn/event_log.hpp"

namespace bsn {

void EventLog::append(const LogRecord& r) noexcept {
  if (count_ < kCapacity) {
    records_[(head_ + count_) % kCapacity] = r;
    ++count_;
  } else {
    records_[head_] = r;
    head_ = (head_ + 1) % kCapacity;
  }
}

LogRecord EventLog::at(std::size_t i) const noexcept { return records_[(head_ + i) % kCapacity]; }

std::size_t EventLog::serialize(std::uint8_t* out, std::size_t cap) const noexcept {
  const std::size_t bytes = count_ * kRecordSize;
  if (bytes > cap || (bytes > 0 && out == nullptr)) {
    return 0;
  }
  for (std::size_t i = 0; i < count_; ++i) {
    const LogRecord r = at(i);
    std::uint8_t* p = out + i * kRecordSize;
    p[0] = static_cast<std::uint8_t>(r.uptime_s & 0xFFU);
    p[1] = static_cast<std::uint8_t>((r.uptime_s >> 8U) & 0xFFU);
    p[2] = static_cast<std::uint8_t>((r.uptime_s >> 16U) & 0xFFU);
    p[3] = static_cast<std::uint8_t>((r.uptime_s >> 24U) & 0xFFU);
    p[4] = static_cast<std::uint8_t>(r.from);
    p[5] = static_cast<std::uint8_t>(r.to);
    p[6] = static_cast<std::uint8_t>(r.ppm & 0xFFU);
    p[7] = static_cast<std::uint8_t>((r.ppm >> 8U) & 0xFFU);
  }
  return bytes;
}

void EventLog::clear() noexcept {
  head_ = 0;
  count_ = 0;
}

bool parse_log_record(const std::uint8_t* data, std::size_t len, std::size_t i, LogRecord& out) noexcept {
  if (data == nullptr || i >= len / EventLog::kRecordSize) return false;
  const std::uint8_t* p = data + i * EventLog::kRecordSize;
  const std::uint8_t last = static_cast<std::uint8_t>(SensorState::Cooldown);
  if (p[4] > last || p[5] > last) return false;
  out.uptime_s = static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8U) |
                 (static_cast<std::uint32_t>(p[2]) << 16U) | (static_cast<std::uint32_t>(p[3]) << 24U);
  out.from = static_cast<SensorState>(p[4]);
  out.to = static_cast<SensorState>(p[5]);
  out.ppm = static_cast<std::uint16_t>(p[6] | (p[7] << 8U));
  return true;
}

}  // namespace bsn
