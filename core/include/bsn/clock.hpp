#pragma once

#include <cstdint>

namespace bsn {

/// Injected time source in milliseconds. The core never reads real time.
class Clock {
 public:
  virtual std::uint32_t now_ms() const noexcept = 0;

 protected:
  ~Clock() = default;
};

/// Wrap-safe deadline check: true when `now` is at or after `deadline` (valid while the two are
/// less than 2^31 ms apart).
constexpr bool time_reached(std::uint32_t now, std::uint32_t deadline) noexcept {
  return static_cast<std::int32_t>(now - deadline) >= 0;
}

}  // namespace bsn
