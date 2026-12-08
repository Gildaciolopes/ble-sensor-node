#include "bsn/frame.hpp"

#include <gtest/gtest.h>

#include <array>
#include <vector>

#include "test_util.hpp"

namespace {

using bsn::DecodeStatus;
using bsn::EncodeStatus;
using bsn_test::hex;

struct Vector {
  const char* name;
  std::uint8_t type;
  std::uint8_t seq;
  const char* payload;  // bytes between LEN and CRC
  const char* frame;
};

const Vector kVectors[] = {
    {"telemetry", 0x01, 40, "B4 00 01 15 0E 00 00", "A5 01 01 28 07 00 B4 00 01 15 0E 00 00 28 B8"},
    {"status", 0x02, 1, "00 01 5E 01 01", "A5 01 02 01 05 00 00 01 5E 01 01 04 66"},
    {"set_threshold", 0x10, 12, "5E 01", "A5 01 10 0C 02 00 5E 01 F9 08"},
    {"fan", 0x11, 13, "01", "A5 01 11 0D 01 00 01 2C FB"},
    {"silence", 0x12, 14, "", "A5 01 12 0E 00 00 93 56"},
    {"get_log", 0x13, 255, "", "A5 01 13 FF 00 00 45 F4"},
    {"log_chunk", 0x20, 7, "0A 00 04 00 DE AD BE EF", "A5 01 20 07 08 00 0A 00 04 00 DE AD BE EF B3 33"},
    {"ack", 0x7E, 41, "0C", "A5 01 7E 29 01 00 0C 1B AB"},
    {"nack", 0x7F, 41, "0C 01", "A5 01 7F 29 02 00 0C 01 DC D1"},
};

TEST(Frame, EncodeMatchesVectors) {
  for (const auto& v : kVectors) {
    const auto payload = hex(v.payload);
    std::array<std::uint8_t, bsn::kMaxFrameSize> out{};
    const auto r = bsn::encode_frame(v.type, v.seq, payload.data(), payload.size(), out.data(), out.size());
    ASSERT_EQ(r.status, EncodeStatus::Ok) << v.name;
    EXPECT_EQ(std::vector<std::uint8_t>(out.begin(), out.begin() + static_cast<long>(r.size)), hex(v.frame))
        << v.name;
  }
}

TEST(Frame, DecodeMatchesVectors) {
  for (const auto& v : kVectors) {
    const auto frame = hex(v.frame);
    const auto payload = hex(v.payload);
    bsn::FrameView view{};
    ASSERT_EQ(bsn::decode_frame(frame.data(), frame.size(), view), DecodeStatus::Ok) << v.name;
    EXPECT_EQ(view.type, v.type) << v.name;
    EXPECT_EQ(view.seq, v.seq) << v.name;
    ASSERT_EQ(view.len, payload.size()) << v.name;
    EXPECT_EQ(std::vector<std::uint8_t>(view.payload, view.payload + view.len), payload) << v.name;
    if (view.len > 0) {
      EXPECT_EQ(view.payload, frame.data() + bsn::kHeaderSize) << v.name;
    }
  }
}

TEST(Frame, EmptyPayloadAcceptsNullptr) {
  std::array<std::uint8_t, 16> out{};
  const auto r = bsn::encode_frame(0x12, 14, nullptr, 0, out.data(), out.size());
  ASSERT_EQ(r.status, EncodeStatus::Ok);
  EXPECT_EQ(r.size, bsn::kFrameOverhead);
}

TEST(Frame, SeqRangeEndpoints) {
  for (const unsigned seq : {0U, 255U}) {
    std::array<std::uint8_t, 16> out{};
    const auto r =
        bsn::encode_frame(0x13, static_cast<std::uint8_t>(seq), nullptr, 0, out.data(), out.size());
    ASSERT_EQ(r.status, EncodeStatus::Ok);
    bsn::FrameView view{};
    ASSERT_EQ(bsn::decode_frame(out.data(), r.size, view), DecodeStatus::Ok);
    EXPECT_EQ(view.seq, seq);
  }
}

TEST(Frame, MaxPayloadRoundTrips) {
  std::vector<std::uint8_t> payload(bsn::kMaxPayload);
  for (std::size_t i = 0; i < payload.size(); ++i) {
    payload[i] = static_cast<std::uint8_t>(i * 7U);
  }
  std::vector<std::uint8_t> out(bsn::kMaxFrameSize);
  const auto r = bsn::encode_frame(0x20, 3, payload.data(), payload.size(), out.data(), out.size());
  ASSERT_EQ(r.status, EncodeStatus::Ok);
  EXPECT_EQ(r.size, bsn::kMaxFrameSize);
  bsn::FrameView view{};
  ASSERT_EQ(bsn::decode_frame(out.data(), r.size, view), DecodeStatus::Ok);
  EXPECT_EQ(view.len, bsn::kMaxPayload);
  EXPECT_EQ(std::vector<std::uint8_t>(view.payload, view.payload + view.len), payload);
}

TEST(Frame, PayloadOneOverMaxIsRejected) {
  std::vector<std::uint8_t> payload(bsn::kMaxPayload + 1);
  std::vector<std::uint8_t> out(bsn::kMaxFrameSize + 16, 0xEE);
  const auto r = bsn::encode_frame(0x20, 3, payload.data(), payload.size(), out.data(), out.size());
  EXPECT_EQ(r.status, EncodeStatus::PayloadTooLarge);
  EXPECT_EQ(r.size, 0U);
  for (const auto b : out) {
    ASSERT_EQ(b, 0xEE);
  }
}

TEST(Frame, BufferTooSmallWritesNothing) {
  const auto payload = hex("5E 01");
  const std::size_t needed = bsn::kFrameOverhead + payload.size();
  for (std::size_t cap = 0; cap < needed; ++cap) {
    std::array<std::uint8_t, 32> buf{};
    buf.fill(0xCC);
    const auto r = bsn::encode_frame(0x10, 12, payload.data(), payload.size(), buf.data(), cap);
    EXPECT_EQ(r.status, EncodeStatus::BufferTooSmall) << cap;
    EXPECT_EQ(r.size, 0U);
    for (const auto b : buf) {
      ASSERT_EQ(b, 0xCC) << cap;
    }
  }
}

TEST(Frame, NullPayloadWithLengthIsInvalid) {
  std::array<std::uint8_t, 16> out{};
  const auto r = bsn::encode_frame(0x10, 1, nullptr, 2, out.data(), out.size());
  EXPECT_EQ(r.status, EncodeStatus::InvalidValue);
  EXPECT_EQ(r.size, 0U);
}

TEST(Frame, DecodeIncomplete) {
  const auto frame = hex("A5 01 20 07 08 00 0A 00 04 00 DE AD BE EF B3 33");
  bsn::FrameView view{};
  EXPECT_EQ(bsn::decode_frame(nullptr, 0, view), DecodeStatus::Incomplete);
  for (std::size_t n = 1; n < frame.size(); ++n) {
    EXPECT_EQ(bsn::decode_frame(frame.data(), n, view), DecodeStatus::Incomplete) << n;
  }
}

TEST(Frame, DecodeBadSof) {
  auto frame = hex("A5 01 11 0D 01 00 01 2C FB");
  frame[0] = 0xA4;
  bsn::FrameView view{};
  EXPECT_EQ(bsn::decode_frame(frame.data(), frame.size(), view), DecodeStatus::BadSof);
}

TEST(Frame, DecodeBadVersion) {
  auto frame = hex("A5 01 11 0D 01 00 01 2C FB");
  frame[1] = 0x02;
  bsn::FrameView view{};
  EXPECT_EQ(bsn::decode_frame(frame.data(), frame.size(), view), DecodeStatus::BadVersion);
}

TEST(Frame, DecodeBadLength) {
  // LEN = 507 (0x01FB) is one above the maximum.
  const auto frame = hex("A5 01 11 0D FB 01 00 00");
  bsn::FrameView view{};
  EXPECT_EQ(bsn::decode_frame(frame.data(), frame.size(), view), DecodeStatus::BadLength);
}

TEST(Frame, DecodeBadCrc) {
  const auto good = hex("A5 01 10 0C 02 00 5E 01 F9 08");
  bsn::FrameView view{};
  // Corrupt each byte after SOF/VER in turn, including both CRC bytes.
  for (std::size_t i = 2; i < good.size(); ++i) {
    auto frame = good;
    frame[i] ^= 0x01;
    const auto status = bsn::decode_frame(frame.data(), frame.size(), view);
    if (i == 4 || i == 5) {
      EXPECT_NE(status, DecodeStatus::Ok) << i;  // LEN change: length or crc error
    } else {
      EXPECT_EQ(status, DecodeStatus::BadCrc) << i;
    }
  }
}

TEST(Frame, DecodeTrailingBytes) {
  auto frame = hex("A5 01 11 0D 01 00 01 2C FB");
  frame.push_back(0x00);
  bsn::FrameView view{};
  EXPECT_EQ(bsn::decode_frame(frame.data(), frame.size(), view), DecodeStatus::TrailingBytes);
}

}  // namespace
