#pragma once

#include <cstddef>
#include <cstdint>

namespace bsn {

/// Probabilities in parts per million (0 = never, 1,000,000 = always).
struct FaultSettings {
  std::uint32_t drop_ppm = 0;
  std::uint32_t corrupt_ppm = 0;
  std::uint32_t duplicate_ppm = 0;
};

struct FaultStats {
  std::uint32_t dropped = 0;
  std::uint32_t corrupted = 0;
  std::uint32_t duplicated = 0;
};

/// What to do with one packet.
struct FaultDecision {
  bool drop = false;     // discard the packet (corrupt and duplicate are then false)
  bool corrupt = false;  // flip bit `bit_index` (0 = LSB of byte 0); only when len > 0
  std::size_t bit_index = 0;
  bool duplicate = false;  // deliver the packet twice
};

/// Seeded packet fault injector. Allocation-free, no I/O. Not thread safe.
///
/// RNG draws per decide() call are fixed, whatever the settings (SplitMix64, value % 1,000,000
/// compared with the ppm):
///   1. drop, 2. corrupt, 3. duplicate, 4. bit index (only when corrupt was drawn, the packet
///   was not dropped and len > 0).
/// So a given seed and packet-length sequence always yields the same decisions.
class FaultInjector {
 public:
  static constexpr std::uint32_t kPpmScale = 1'000'000U;

  /// Restarts the sequence from `seed` and clears the stats. Settings above kPpmScale are clamped.
  void configure(const FaultSettings& settings, std::uint64_t seed) noexcept;
  FaultDecision decide(std::size_t len) noexcept;
  const FaultSettings& settings() const noexcept { return settings_; }
  const FaultStats& stats() const noexcept { return stats_; }

 private:
  std::uint64_t next() noexcept;
  bool roll(std::uint32_t ppm) noexcept;

  FaultSettings settings_{};
  FaultStats stats_{};
  std::uint64_t state_ = 0;
};

}  // namespace bsn
