#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "bsn/frame.hpp"
#include "bsn/protocol.hpp"

namespace bsn {

/// Why the parser rejected a candidate frame start (same events as the ParserStats counters).
enum class RejectReason : std::uint8_t { BadVersion, BadLength, BadCrc };

/// Receives validated frames from FrameParser.
class FrameSink {
 public:
  /// Called once per valid frame; `frame` (and its payload) is valid only during the call.
  /// Must not call `feed()` on the same parser (not re-entrant); calling `reset()` is allowed.
  virtual void on_frame(const FrameView& frame) = 0;

  /// Called once per rejected candidate, at the same points the matching ParserStats counter is
  /// incremented. Default: ignore. Same re-entrancy rules as `on_frame`.
  virtual void on_reject(RejectReason /*reason*/) {}

 protected:
  ~FrameSink() = default;
};

struct ParserStats {
  std::uint32_t frames = 0;
  std::uint32_t bytes_discarded = 0;
  std::uint32_t bad_version = 0;
  std::uint32_t bad_length = 0;
  std::uint32_t bad_crc = 0;
};

/// Streaming frame parser with resynchronization. Fixed memory, no allocation.
class FrameParser {
 public:
  /// Appends bytes in any piece size; calls `sink.on_frame` for every valid frame found.
  void feed(const std::uint8_t* data, std::size_t len, FrameSink& sink) noexcept;

  /// Drops the partial frame; stats are kept.
  void reset() noexcept;

  const ParserStats& stats() const noexcept { return stats_; }

  /// Bytes currently buffered (always <= kMaxFrameSize).
  std::size_t pending() const noexcept { return fill_; }

 private:
  void process(FrameSink& sink) noexcept;
  void drop(std::size_t n, bool count_discarded) noexcept;

  std::array<std::uint8_t, kMaxFrameSize> buf_{};
  std::size_t fill_ = 0;
  ParserStats stats_{};
};

}  // namespace bsn
