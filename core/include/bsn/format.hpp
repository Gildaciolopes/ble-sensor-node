#pragma once

#include <cstddef>
#include <cstdint>

#include "bsn/frame.hpp"
#include "bsn/parser.hpp"

namespace bsn {

/// A buffer of this size always holds the longest line `format_frame` can produce
/// (a 502-byte LOG_CHUNK: 1004 hex digits plus the fixed text), including the NUL.
inline constexpr std::size_t kFormatMaxLine = 1100;

/// Formats one valid frame as a single human-readable line, without a trailing newline:
///   CMD SET_THRESHOLD seq=12 value=350ppm crc=OK
/// See docs/protocol.md ("Human-readable form") for every line.
///
/// snprintf-like: returns the length the full line has (without the NUL), writes at most
/// `cap - 1` characters plus a NUL when `cap > 0`, and writes nothing when `cap == 0`
/// (`out` may then be nullptr). No I/O, no allocation.
std::size_t format_frame(const FrameView& frame, char* out, std::size_t cap) noexcept;

/// "BAD_VERSION", "BAD_LENGTH" or "BAD_CRC".
const char* reject_reason_name(RejectReason reason) noexcept;

/// "OK", "REJECTED_STATE", "REJECTED_VALUE", "BUSY"; "?" for an unknown value.
const char* ack_result_name(AckResult result) noexcept;

}  // namespace bsn
