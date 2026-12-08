#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "bsn/parser.hpp"

namespace bsn_test {

/// Deterministic PRNG (same sequence on every platform and standard library).
class SplitMix64 {
 public:
  explicit SplitMix64(std::uint64_t seed) : state_(seed) {}

  std::uint64_t next() {
    state_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27U)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31U);
  }

  /// Value in [0, n); n must be > 0. Modulo bias is irrelevant for tests.
  std::uint64_t below(std::uint64_t n) { return next() % n; }

 private:
  std::uint64_t state_;
};

/// Parses "A5 01 0F ..." (hex pairs separated by spaces) into bytes.
inline std::vector<std::uint8_t> hex(const std::string& text) {
  std::vector<std::uint8_t> bytes;
  int high = -1;
  for (const char c : text) {
    int v = -1;
    if (c >= '0' && c <= '9') {
      v = c - '0';
    } else if (c >= 'A' && c <= 'F') {
      v = c - 'A' + 10;
    } else if (c >= 'a' && c <= 'f') {
      v = c - 'a' + 10;
    } else {
      continue;
    }
    if (high < 0) {
      high = v;
    } else {
      bytes.push_back(static_cast<std::uint8_t>((high << 4) | v));
      high = -1;
    }
  }
  return bytes;
}

/// Stores a copy of every frame delivered by the parser.
class CollectingSink : public bsn::FrameSink {
 public:
  struct Frame {
    std::uint8_t type;
    std::uint8_t seq;
    std::vector<std::uint8_t> payload;
  };

  void on_frame(const bsn::FrameView& frame) override {
    Frame f{frame.type, frame.seq, {}};
    if (frame.len > 0) {
      f.payload.assign(frame.payload, frame.payload + frame.len);
    }
    frames.push_back(std::move(f));
  }

  std::vector<Frame> frames;
};

}  // namespace bsn_test
