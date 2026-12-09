#pragma once

// Pure firmware helpers: no Arduino headers, no I/O, no heap. Host-tested with `pio test -e native`.

#include <cstddef>
#include <cstdint>

#include "bsn/protocol.hpp"
#include "bsn/sensor.hpp"

namespace bsnfw {

/// Longest accepted input line (same bound as the longest line `bsn::format_frame` can print).
inline constexpr std::size_t kMaxHexLine = 1100;
/// Bytes a single input line can decode to (two hex digits per byte).
inline constexpr std::size_t kMaxHexLineBytes = kMaxHexLine / 2;
/// A buffer of this size holds the longest `format_hex_line` output, including the NUL.
inline constexpr std::size_t kMaxHexOut = 2300;

enum class HexEvent : std::uint8_t {
  None,   // line not finished, or a blank / comment-only line
  Bytes,  // a line was decoded: bytes() / size() are valid until the next feed()
  Error   // a line was rejected: error() says why; no bytes were produced
};

enum class HexError : std::uint8_t { None, NotHex, TooLong };

/// Accumulates characters and decodes one input line at a time. Input rules match `bsn-decode`:
/// hex bytes separated by whitespace, ':' or ','; optional 0x prefixes; '#' starts a comment that
/// runs to the end of the line. A line is all or nothing: one bad token rejects the whole line.
class HexLineReader {
 public:
  HexEvent feed(char c) noexcept;

  const std::uint8_t* bytes() const noexcept { return bytes_; }
  std::size_t size() const noexcept { return byte_count_; }
  HexError error() const noexcept { return error_; }

 private:
  HexEvent finish_line() noexcept;

  char line_[kMaxHexLine] = {};
  std::uint8_t bytes_[kMaxHexLineBytes] = {};
  std::size_t fill_ = 0;
  std::size_t byte_count_ = 0;
  bool in_comment_ = false;
  bool overflow_ = false;
  bool prev_cr_ = false;  // the LF of a CRLF pair is not a second line end
  HexError error_ = HexError::None;
};

/// Formats one complete frame as `> HEX  # <decoded line>` (no trailing newline). A buffer that is
/// not a valid frame gets the comment `# undecodable`. snprintf-like: returns the length written
/// (without the NUL), truncated to `cap - 1`; writes nothing when `cap == 0`.
std::size_t format_hex_line(const std::uint8_t* frame, std::size_t len, char* out, std::size_t cap) noexcept;

/// Linear ADC mapping: 0..4095 counts to 0..1000 ppm, rounded to nearest, clamped. Simulated
/// calibration only; a real MQ2 needs its own.
std::uint16_t adc_to_ppm(int raw) noexcept;

/// Which GATT characteristic carries an outgoing frame (docs/protocol.md "BLE mapping"). Chosen by
/// the TYPE byte, like `FrameRouter` in the Swift code.
enum class Route : std::uint8_t { None, Telemetry, Response, Status };

Route route_frame(const std::uint8_t* frame, std::size_t len) noexcept;

struct Outputs {
  bool buzzer = false;
  bool fan = false;
  bool operator==(const Outputs& o) const noexcept { return buzzer == o.buzzer && fan == o.fan; }
};

/// The GPIO outputs are exactly what the sensor machine says; nothing else decides them.
Outputs mirror(const bsn::SensorMachine& sensor) noexcept;

}  // namespace bsnfw
