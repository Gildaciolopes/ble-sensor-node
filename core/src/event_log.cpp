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

}  // namespace bsn
