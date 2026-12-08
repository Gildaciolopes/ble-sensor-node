#include "bsn/crc16.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>

namespace {

std::uint16_t crc_of(const char* s) {
  return bsn::crc16(reinterpret_cast<const std::uint8_t*>(s), std::strlen(s));
}

TEST(Crc16, StandardCheckValue) { EXPECT_EQ(crc_of("123456789"), 0x29B1); }

TEST(Crc16, EmptyInputReturnsInit) { EXPECT_EQ(bsn::crc16(nullptr, 0), bsn::kCrc16Init); }

TEST(Crc16, IncrementalEqualsOneShot) {
  const char* msg = "123456789";
  const auto* bytes = reinterpret_cast<const std::uint8_t*>(msg);
  std::uint16_t crc = bsn::crc16_update(bsn::kCrc16Init, bytes, 4);
  crc = bsn::crc16_update(crc, bytes + 4, 5);
  EXPECT_EQ(crc, 0x29B1);
}

TEST(Crc16, SingleBitFlipIsDetected) {
  std::array<std::uint8_t, 6> frame{0x01, 0x10, 0x0C, 0x02, 0x5E, 0x01};
  const std::uint16_t original = bsn::crc16(frame.data(), frame.size());
  for (std::size_t byte = 0; byte < frame.size(); ++byte) {
    for (int bit = 0; bit < 8; ++bit) {
      frame[byte] ^= static_cast<std::uint8_t>(1U << bit);
      EXPECT_NE(bsn::crc16(frame.data(), frame.size()), original) << "byte " << byte << " bit " << bit;
      frame[byte] ^= static_cast<std::uint8_t>(1U << bit);
    }
  }
}

}  // namespace
