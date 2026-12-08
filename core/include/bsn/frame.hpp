#pragma once

#include <cstddef>
#include <cstdint>

#include "bsn/protocol.hpp"

namespace bsn {

struct FrameView {
  std::uint8_t type;  // raw TYPE byte, may be unknown
  std::uint8_t seq;
  const std::uint8_t* payload;  // non-owning; nullptr allowed when len == 0
  std::uint16_t len;
};

enum class EncodeStatus : std::uint8_t { Ok, BufferTooSmall, PayloadTooLarge, InvalidValue };

/// `size` is the number of bytes written on Ok, otherwise 0.
struct EncodeResult {
  EncodeStatus status;
  std::size_t size;
};

enum class DecodeStatus : std::uint8_t {
  Ok,
  Incomplete,
  BadSof,
  BadVersion,
  BadLength,
  BadCrc,
  TrailingBytes
};

/// Writes SOF..CRC into out[0..size). Nothing is written when status != Ok.
EncodeResult encode_frame(std::uint8_t type, std::uint8_t seq, const std::uint8_t* payload, std::size_t len,
                          std::uint8_t* out, std::size_t cap) noexcept;

/// Decodes exactly one frame occupying the whole buffer. `out.payload` points into `data`.
/// Header fields are checked as soon as their bytes are present; `out` is unspecified unless Ok.
DecodeStatus decode_frame(const std::uint8_t* data, std::size_t len, FrameView& out) noexcept;

}  // namespace bsn
