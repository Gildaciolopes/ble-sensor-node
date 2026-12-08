#include "bsn/frame.hpp"

#include <cstring>

#include "bsn/crc16.hpp"

namespace bsn {

EncodeResult encode_frame(std::uint8_t type, std::uint8_t seq, const std::uint8_t* payload, std::size_t len,
                          std::uint8_t* out, std::size_t cap) noexcept {
  if (len > kMaxPayload) {
    return {EncodeStatus::PayloadTooLarge, 0};
  }
  if (len > 0 && payload == nullptr) {
    return {EncodeStatus::InvalidValue, 0};
  }
  const std::size_t total = kFrameOverhead + len;
  if (cap < total || out == nullptr) {
    return {EncodeStatus::BufferTooSmall, 0};
  }
  out[0] = kSof;
  out[1] = kVersion;
  out[2] = type;
  out[3] = seq;
  out[4] = static_cast<std::uint8_t>(len & 0xFFU);
  out[5] = static_cast<std::uint8_t>((len >> 8U) & 0xFFU);
  if (len > 0) {
    std::memcpy(out + kHeaderSize, payload, len);
  }
  // CRC covers VER..PAYLOAD (everything except SOF and the CRC itself).
  const std::uint16_t crc = crc16(out + 1, total - 1 - kCrcSize);
  out[total - 2] = static_cast<std::uint8_t>(crc & 0xFFU);
  out[total - 1] = static_cast<std::uint8_t>((crc >> 8U) & 0xFFU);
  return {EncodeStatus::Ok, total};
}

DecodeStatus decode_frame(const std::uint8_t* data, std::size_t len, FrameView& out) noexcept {
  if (len < 1) {
    return DecodeStatus::Incomplete;
  }
  if (data[0] != kSof) {
    return DecodeStatus::BadSof;
  }
  if (len < 2) {
    return DecodeStatus::Incomplete;
  }
  if (data[1] != kVersion) {
    return DecodeStatus::BadVersion;
  }
  if (len < kHeaderSize) {
    return DecodeStatus::Incomplete;
  }
  const std::size_t payload_len =
      static_cast<std::size_t>(data[4]) | (static_cast<std::size_t>(data[5]) << 8U);
  if (payload_len > kMaxPayload) {
    return DecodeStatus::BadLength;
  }
  const std::size_t total = kFrameOverhead + payload_len;
  if (len < total) {
    return DecodeStatus::Incomplete;
  }
  if (len > total) {
    return DecodeStatus::TrailingBytes;
  }
  const std::uint16_t expected = crc16(data + 1, total - 1 - kCrcSize);
  const std::uint16_t actual = static_cast<std::uint16_t>(static_cast<unsigned>(data[total - 2]) |
                                                          (static_cast<unsigned>(data[total - 1]) << 8U));
  if (expected != actual) {
    return DecodeStatus::BadCrc;
  }
  out.type = data[2];
  out.seq = data[3];
  out.payload = payload_len > 0 ? data + kHeaderSize : nullptr;
  out.len = static_cast<std::uint16_t>(payload_len);
  return DecodeStatus::Ok;
}

}  // namespace bsn
