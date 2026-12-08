#include "bsn/crc16.hpp"

namespace bsn {

std::uint16_t crc16_update(std::uint16_t crc, const std::uint8_t* data, std::size_t len) noexcept {
  for (std::size_t i = 0; i < len; ++i) {
    std::uint32_t acc = crc ^ (static_cast<std::uint32_t>(data[i]) << 8U);
    for (int bit = 0; bit < 8; ++bit) {
      acc = (acc & 0x8000U) != 0U ? (acc << 1U) ^ 0x1021U : acc << 1U;
    }
    crc = static_cast<std::uint16_t>(acc & 0xFFFFU);
  }
  return crc;
}

std::uint16_t crc16(const std::uint8_t* data, std::size_t len) noexcept {
  return crc16_update(kCrc16Init, data, len);
}

}  // namespace bsn
