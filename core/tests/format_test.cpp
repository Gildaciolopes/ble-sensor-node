#include "bsn/format.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <string>
#include <vector>

#include "bsn/frame.hpp"
#include "test_util.hpp"

namespace {

using bsn_test::hex;

std::string format_view(const bsn::FrameView& view) {
  std::array<char, bsn::kFormatMaxLine> buf{};
  const std::size_t n = bsn::format_frame(view, buf.data(), buf.size());
  EXPECT_EQ(n, std::strlen(buf.data()));
  return std::string(buf.data(), n);
}

std::string format(const std::string& frame_hex) {
  const auto frame = hex(frame_hex);
  bsn::FrameView view{};
  EXPECT_EQ(bsn::decode_frame(frame.data(), frame.size(), view), bsn::DecodeStatus::Ok) << frame_hex;
  return format_view(view);
}

/// Builds a valid frame (any type, any payload) through the encoder.
std::string format_raw(std::uint8_t type, std::uint8_t seq, const std::string& payload_hex) {
  const auto payload = hex(payload_hex);
  std::array<std::uint8_t, bsn::kMaxFrameSize> out{};
  const auto r = bsn::encode_frame(type, seq, payload.data(), payload.size(), out.data(), out.size());
  EXPECT_EQ(r.status, bsn::EncodeStatus::Ok);
  bsn::FrameView view{};
  EXPECT_EQ(bsn::decode_frame(out.data(), r.size, view), bsn::DecodeStatus::Ok);
  return format_view(view);
}

// Vectors from specs/001-frame-codec/contracts/test-vectors.md.
TEST(Format, Telemetry) {
  EXPECT_EQ(format("A5 01 01 28 07 00 B4 00 01 15 0E 00 00 28 B8"),
            "TELEMETRY seq=40 ppm=180 state=MONITORING uptime=3605s crc=OK");
}

TEST(Format, Status) {
  EXPECT_EQ(format("A5 01 02 01 05 00 00 01 5E 01 01 04 66"),
            "STATUS seq=1 fw=1.0 threshold=350ppm fan=ON crc=OK");
}

TEST(Format, StatusFanOffAndMinorVersion) {
  EXPECT_EQ(format_raw(0x02, 2, "03 02 64 00 00"), "STATUS seq=2 fw=2.3 threshold=100ppm fan=OFF crc=OK");
}

TEST(Format, SetThreshold) {
  EXPECT_EQ(format("A5 01 10 0C 02 00 5E 01 F9 08"), "CMD SET_THRESHOLD seq=12 value=350ppm crc=OK");
}

TEST(Format, Fan) {
  EXPECT_EQ(format("A5 01 11 0D 01 00 01 2C FB"), "CMD FAN seq=13 on=1 crc=OK");
  EXPECT_EQ(format_raw(0x11, 13, "00"), "CMD FAN seq=13 on=0 crc=OK");
}

TEST(Format, SilenceAlarm) {
  EXPECT_EQ(format("A5 01 12 0E 00 00 93 56"), "CMD SILENCE_ALARM seq=14 crc=OK");
}

TEST(Format, GetLog) { EXPECT_EQ(format("A5 01 13 FF 00 00 45 F4"), "CMD GET_LOG seq=255 crc=OK"); }

TEST(Format, LogChunkDataIsUppercaseHexWithoutSpaces) {
  EXPECT_EQ(format("A5 01 20 07 08 00 0A 00 04 00 DE AD BE EF B3 33"),
            "LOG_CHUNK seq=7 total=10 offset=4 len=4 data=DEADBEEF crc=OK");
}

TEST(Format, LogChunkEmptyData) {
  EXPECT_EQ(format_raw(0x20, 1, "00 00 00 00"), "LOG_CHUNK seq=1 total=0 offset=0 len=0 data= crc=OK");
}

TEST(Format, LogChunkLowNibblesKeepLeadingZero) {
  EXPECT_EQ(format_raw(0x20, 2, "04 00 00 00 0A BC 0D EF"),
            "LOG_CHUNK seq=2 total=4 offset=0 len=4 data=0ABC0DEF crc=OK");
}

TEST(Format, Ack) {
  EXPECT_EQ(format("A5 01 7E 29 02 00 0C 00 5D 84"), "ACK seq=41 acked=12 result=OK crc=OK");
}

TEST(Format, EveryAckResult) {
  EXPECT_EQ(format_raw(0x7E, 1, "01 01"), "ACK seq=1 acked=1 result=REJECTED_STATE crc=OK");
  EXPECT_EQ(format_raw(0x7E, 1, "01 02"), "ACK seq=1 acked=1 result=REJECTED_VALUE crc=OK");
  EXPECT_EQ(format_raw(0x7E, 1, "01 03"), "ACK seq=1 acked=1 result=BUSY crc=OK");
  EXPECT_STREQ(bsn::ack_result_name(static_cast<bsn::AckResult>(9)), "?");
}

TEST(Format, Nack) {
  EXPECT_EQ(format("A5 01 7F 29 02 00 0C 01 DC D1"), "NACK seq=41 nacked=12 reason=BAD_CRC crc=OK");
}

TEST(Format, EveryNackReason) {
  EXPECT_EQ(format_raw(0x7F, 1, "01 02"), "NACK seq=1 nacked=1 reason=UNKNOWN_TYPE crc=OK");
  EXPECT_EQ(format_raw(0x7F, 1, "01 03"), "NACK seq=1 nacked=1 reason=BAD_LENGTH crc=OK");
  EXPECT_EQ(format_raw(0x7F, 1, "01 04"), "NACK seq=1 nacked=1 reason=INVALID_VALUE crc=OK");
  EXPECT_EQ(format_raw(0x7F, 1, "01 05"), "NACK seq=1 nacked=1 reason=BUSY crc=OK");
}

TEST(Format, EveryState) {
  EXPECT_EQ(format_raw(0x01, 0, "00 00 00 0A 00 00 00"),
            "TELEMETRY seq=0 ppm=0 state=IDLE uptime=10s crc=OK");
  EXPECT_EQ(format_raw(0x01, 0, "00 00 02 00 00 00 00"),
            "TELEMETRY seq=0 ppm=0 state=ALARM uptime=0s crc=OK");
  EXPECT_EQ(format_raw(0x01, 0, "FF FF 03 FF FF FF FF"),
            "TELEMETRY seq=0 ppm=65535 state=VENTING uptime=4294967295s crc=OK");
  EXPECT_EQ(format_raw(0x01, 0, "00 00 04 00 00 00 00"),
            "TELEMETRY seq=0 ppm=0 state=COOLDOWN uptime=0s crc=OK");
}

TEST(Format, UnknownType) {
  EXPECT_EQ(format_raw(0x55, 3, "01 02"), "UNKNOWN type=0x55 seq=3 len=2 crc=OK");
  EXPECT_EQ(format_raw(0x00, 255, ""), "UNKNOWN type=0x00 seq=255 len=0 crc=OK");
}

TEST(Format, InvalidPayloadBadLength) {
  EXPECT_EQ(format_raw(0x01, 5, "01 02"), "TELEMETRY seq=5 payload=INVALID(BAD_LENGTH) crc=OK");
  EXPECT_EQ(format_raw(0x02, 5, ""), "STATUS seq=5 payload=INVALID(BAD_LENGTH) crc=OK");
  EXPECT_EQ(format_raw(0x10, 5, "01"), "CMD SET_THRESHOLD seq=5 payload=INVALID(BAD_LENGTH) crc=OK");
  EXPECT_EQ(format_raw(0x11, 5, ""), "CMD FAN seq=5 payload=INVALID(BAD_LENGTH) crc=OK");
  EXPECT_EQ(format_raw(0x12, 5, "00"), "CMD SILENCE_ALARM seq=5 payload=INVALID(BAD_LENGTH) crc=OK");
  EXPECT_EQ(format_raw(0x13, 5, "00"), "CMD GET_LOG seq=5 payload=INVALID(BAD_LENGTH) crc=OK");
  EXPECT_EQ(format_raw(0x20, 5, "00"), "LOG_CHUNK seq=5 payload=INVALID(BAD_LENGTH) crc=OK");
  EXPECT_EQ(format_raw(0x7E, 5, ""), "ACK seq=5 payload=INVALID(BAD_LENGTH) crc=OK");
  EXPECT_EQ(format_raw(0x7F, 5, "01"), "NACK seq=5 payload=INVALID(BAD_LENGTH) crc=OK");
}

TEST(Format, InvalidPayloadInvalidValue) {
  EXPECT_EQ(format_raw(0x01, 6, "00 00 09 00 00 00 00"),
            "TELEMETRY seq=6 payload=INVALID(INVALID_VALUE) crc=OK");
  EXPECT_EQ(format_raw(0x11, 6, "02"), "CMD FAN seq=6 payload=INVALID(INVALID_VALUE) crc=OK");
  EXPECT_EQ(format_raw(0x7F, 6, "01 09"), "NACK seq=6 payload=INVALID(INVALID_VALUE) crc=OK");
}

TEST(Format, RejectReasonNames) {
  EXPECT_STREQ(bsn::reject_reason_name(bsn::RejectReason::BadVersion), "BAD_VERSION");
  EXPECT_STREQ(bsn::reject_reason_name(bsn::RejectReason::BadLength), "BAD_LENGTH");
  EXPECT_STREQ(bsn::reject_reason_name(bsn::RejectReason::BadCrc), "BAD_CRC");
}

TEST(FormatBuffer, ReturnsFullLengthAndTruncates) {
  const auto frame = hex("A5 01 10 0C 02 00 5E 01 F9 08");
  bsn::FrameView view{};
  ASSERT_EQ(bsn::decode_frame(frame.data(), frame.size(), view), bsn::DecodeStatus::Ok);
  const std::string full = "CMD SET_THRESHOLD seq=12 value=350ppm crc=OK";

  EXPECT_EQ(bsn::format_frame(view, nullptr, 0), full.size());

  for (const std::size_t cap :
       {std::size_t{1}, std::size_t{2}, std::size_t{10}, full.size(), full.size() + 1}) {
    std::vector<char> buf(cap + 4, 'x');  // canary after the buffer
    const std::size_t n = bsn::format_frame(view, buf.data(), cap);
    EXPECT_EQ(n, full.size()) << cap;
    const std::size_t written = cap - 1 < full.size() ? cap - 1 : full.size();
    EXPECT_EQ(std::string(buf.data(), written), full.substr(0, written)) << cap;
    EXPECT_EQ(buf[written], '\0') << cap;
    for (std::size_t i = cap; i < buf.size(); ++i) {
      EXPECT_EQ(buf[i], 'x') << "overrun at cap " << cap;
    }
  }
}

TEST(FormatBuffer, CapZeroWritesNothing) {
  const auto frame = hex("A5 01 12 0E 00 00 93 56");
  bsn::FrameView view{};
  ASSERT_EQ(bsn::decode_frame(frame.data(), frame.size(), view), bsn::DecodeStatus::Ok);
  char c = 'x';
  EXPECT_EQ(bsn::format_frame(view, &c, 0), std::strlen("CMD SILENCE_ALARM seq=14 crc=OK"));
  EXPECT_EQ(c, 'x');
}

TEST(FormatBuffer, LogChunkTruncatedInsideHexData) {
  const auto frame = hex("A5 01 20 07 08 00 0A 00 04 00 DE AD BE EF B3 33");
  bsn::FrameView view{};
  ASSERT_EQ(bsn::decode_frame(frame.data(), frame.size(), view), bsn::DecodeStatus::Ok);
  const std::string full = "LOG_CHUNK seq=7 total=10 offset=4 len=4 data=DEADBEEF crc=OK";
  std::array<char, 50> buf{};
  const std::size_t n = bsn::format_frame(view, buf.data(), buf.size());
  EXPECT_EQ(n, full.size());
  EXPECT_EQ(std::string(buf.data()), full.substr(0, 49));
}

TEST(Format, MaxLogChunkFitsInDocumentedBuffer) {
  // Largest payload: 4 header bytes + 502 data bytes.
  std::vector<std::uint8_t> payload(bsn::kMaxPayload, 0xAB);
  payload[0] = 0xFF;
  payload[1] = 0xFF;
  payload[2] = 0xFF;
  payload[3] = 0xFF;
  std::array<std::uint8_t, bsn::kMaxFrameSize> out{};
  const auto r = bsn::encode_frame(0x20, 255, payload.data(), payload.size(), out.data(), out.size());
  ASSERT_EQ(r.status, bsn::EncodeStatus::Ok);
  bsn::FrameView view{};
  ASSERT_EQ(bsn::decode_frame(out.data(), r.size, view), bsn::DecodeStatus::Ok);
  std::array<char, bsn::kFormatMaxLine> buf{};
  const std::size_t n = bsn::format_frame(view, buf.data(), buf.size());
  EXPECT_LT(n, buf.size());
  EXPECT_EQ(std::strlen(buf.data()), n);
}

}  // namespace
