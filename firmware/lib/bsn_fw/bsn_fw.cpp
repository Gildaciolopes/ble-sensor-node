#include "bsn_fw.hpp"

#include "bsn/format.hpp"
#include "bsn/frame.hpp"

namespace bsnfw {

namespace {

int hex_value(char c) noexcept {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// '>' lets a device output line ("> A5 01 ...  # ...") be pasted back as input.
bool is_separator(char c) noexcept { return c == ' ' || c == '\t' || c == ':' || c == ',' || c == '>'; }

}  // namespace

HexEvent HexLineReader::feed(char c) noexcept {
  // CR, LF or CRLF end a line.
  const bool lf_after_cr = c == '\n' && prev_cr_;
  prev_cr_ = c == '\r';
  if (lf_after_cr) {
    return HexEvent::None;
  }
  if (c == '\n' || c == '\r') {
    return finish_line();
  }
  if (in_comment_ || overflow_) {
    return HexEvent::None;
  }
  if (c == '#') {
    in_comment_ = true;
    return HexEvent::None;
  }
  if (fill_ >= kMaxHexLine) {
    overflow_ = true;
    return HexEvent::None;
  }
  line_[fill_++] = c;
  return HexEvent::None;
}

HexEvent HexLineReader::finish_line() noexcept {
  const std::size_t n = fill_;
  const bool overflow = overflow_;
  fill_ = 0;
  in_comment_ = false;
  overflow_ = false;
  byte_count_ = 0;
  error_ = HexError::None;

  if (overflow) {
    error_ = HexError::TooLong;
    return HexEvent::Error;
  }

  std::size_t i = 0;
  while (i < n) {
    if (is_separator(line_[i])) {
      ++i;
      continue;
    }
    std::size_t end = i;
    while (end < n && !is_separator(line_[end])) {
      ++end;
    }
    std::size_t start = i;
    if (end - start >= 2 && line_[start] == '0' && (line_[start + 1] == 'x' || line_[start + 1] == 'X')) {
      start += 2;
    }
    const std::size_t digits = end - start;
    if (digits == 0 || digits % 2 != 0) {
      byte_count_ = 0;
      error_ = HexError::NotHex;
      return HexEvent::Error;
    }
    for (std::size_t k = start; k < end; k += 2) {
      const int hi = hex_value(line_[k]);
      const int lo = hex_value(line_[k + 1]);
      if (hi < 0 || lo < 0) {
        byte_count_ = 0;
        error_ = HexError::NotHex;
        return HexEvent::Error;
      }
      bytes_[byte_count_++] = static_cast<std::uint8_t>(hi * 16 + lo);
    }
    i = end;
  }
  return byte_count_ == 0 ? HexEvent::None : HexEvent::Bytes;
}

std::size_t format_hex_line(const std::uint8_t* frame, std::size_t len, char* out, std::size_t cap) noexcept {
  if (cap == 0) {
    return 0;
  }
  static const char kDigits[] = "0123456789ABCDEF";
  std::size_t pos = 0;
  const auto put = [&](char c) {
    if (pos + 1 < cap) out[pos] = c;
    ++pos;
  };
  put('>');
  put(' ');
  for (std::size_t i = 0; i < len; ++i) {
    put(kDigits[frame[i] >> 4]);
    put(kDigits[frame[i] & 0x0F]);
  }
  put(' ');
  put(' ');
  put('#');
  put(' ');

  bsn::FrameView view{};
  if (bsn::decode_frame(frame, len, view) == bsn::DecodeStatus::Ok) {
    if (pos + 1 < cap) {
      pos += bsn::format_frame(view, out + pos, cap - pos);
    } else {
      pos += bsn::format_frame(view, nullptr, 0);
    }
  } else {
    for (const char* p = "undecodable"; *p != '\0'; ++p) put(*p);
  }
  const std::size_t written = pos < cap ? pos : cap - 1;
  out[written] = '\0';
  return written;
}

std::uint16_t adc_to_ppm(int raw) noexcept {
  constexpr int kAdcMax = 4095;
  constexpr int kPpmMax = 1000;
  if (raw <= 0) return 0;
  if (raw >= kAdcMax) return kPpmMax;
  return static_cast<std::uint16_t>((raw * kPpmMax + kAdcMax / 2) / kAdcMax);
}

Route route_frame(const std::uint8_t* frame, std::size_t len) noexcept {
  constexpr std::size_t kTypeOffset = 2;
  if (frame == nullptr || len <= kTypeOffset) return Route::None;
  switch (static_cast<bsn::MsgType>(frame[kTypeOffset])) {
    case bsn::MsgType::Telemetry:
      return Route::Telemetry;
    case bsn::MsgType::Status:
      return Route::Status;
    case bsn::MsgType::Ack:
    case bsn::MsgType::Nack:
    case bsn::MsgType::LogChunk:
      return Route::Response;
    default:
      return Route::None;
  }
}

Outputs mirror(const bsn::SensorMachine& sensor) noexcept {
  return Outputs{sensor.buzzer_on(), sensor.fan_on()};
}

}  // namespace bsnfw
