#pragma once

#include <cstddef>
#include <cstdint>

namespace bsn {

/// CRC-16/CCITT-FALSE: poly 0x1021, init 0xFFFF, no reflection, no final XOR.
/// Check value: crc16("123456789") == 0x29B1.
std::uint16_t crc16(const std::uint8_t* data, std::size_t len) noexcept;

/// Continue a CRC over a new block, so a frame can be checked without copying it.
std::uint16_t crc16_update(std::uint16_t crc, const std::uint8_t* data, std::size_t len) noexcept;

inline constexpr std::uint16_t kCrc16Init = 0xFFFF;

}  // namespace bsn
