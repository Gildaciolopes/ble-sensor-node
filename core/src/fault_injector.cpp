#include "bsn/fault_injector.hpp"

namespace bsn {

namespace {
std::uint32_t clamp_ppm(std::uint32_t v) noexcept {
  return v > FaultInjector::kPpmScale ? FaultInjector::kPpmScale : v;
}
}  // namespace

void FaultInjector::configure(const FaultSettings& settings, std::uint64_t seed) noexcept {
  settings_.drop_ppm = clamp_ppm(settings.drop_ppm);
  settings_.corrupt_ppm = clamp_ppm(settings.corrupt_ppm);
  settings_.duplicate_ppm = clamp_ppm(settings.duplicate_ppm);
  stats_ = FaultStats{};
  state_ = seed;
}

// SplitMix64.
std::uint64_t FaultInjector::next() noexcept {
  state_ += 0x9E3779B97F4A7C15ULL;
  std::uint64_t z = state_;
  z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
  z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
  return z ^ (z >> 31U);
}

bool FaultInjector::roll(std::uint32_t ppm) noexcept { return next() % kPpmScale < ppm; }

FaultDecision FaultInjector::decide(std::size_t len) noexcept {
  const bool drop = roll(settings_.drop_ppm);
  const bool corrupt = roll(settings_.corrupt_ppm);
  const bool duplicate = roll(settings_.duplicate_ppm);
  FaultDecision d{};
  if (drop) {
    d.drop = true;
    ++stats_.dropped;
    return d;
  }
  if (corrupt && len > 0) {
    d.corrupt = true;
    d.bit_index = static_cast<std::size_t>(next() % (static_cast<std::uint64_t>(len) * 8U));
    ++stats_.corrupted;
  }
  if (duplicate) {
    d.duplicate = true;
    ++stats_.duplicated;
  }
  return d;
}

}  // namespace bsn
