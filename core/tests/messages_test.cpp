#include "bsn/messages.hpp"

#include <gtest/gtest.h>

#include <array>
#include <vector>

#include "test_util.hpp"

namespace {

using bsn::EncodeStatus;
using bsn::FrameView;
using bsn::Message;
using bsn::MsgType;
using bsn::NackReason;
using bsn::PayloadError;
using bsn::SensorState;
using bsn_test::hex;

bool same(const Message& a, const Message& b) {
  if (a.type != b.type) return false;
  switch (a.type) {
    case MsgType::Telemetry:
      return a.telemetry.ppm == b.telemetry.ppm && a.telemetry.state == b.telemetry.state &&
             a.telemetry.uptime_s == b.telemetry.uptime_s;
    case MsgType::Status:
      return a.status.fw_version == b.status.fw_version && a.status.threshold_ppm == b.status.threshold_ppm &&
             a.status.fan_on == b.status.fan_on;
    case MsgType::CmdSetThreshold:
      return a.set_threshold.threshold_ppm == b.set_threshold.threshold_ppm;
    case MsgType::CmdFan:
      return a.fan.on == b.fan.on;
    case MsgType::CmdSilenceAlarm:
    case MsgType::CmdGetLog:
      return true;
    case MsgType::LogChunk: {
      const auto& x = a.log_chunk;
      const auto& y = b.log_chunk;
      if (x.total_len != y.total_len || x.offset != y.offset || x.data_len != y.data_len) return false;
      for (std::size_t i = 0; i < x.data_len; ++i) {
        if (x.data[i] != y.data[i]) return false;
      }
      return true;
    }
    case MsgType::Ack:
      return a.ack.acked_seq == b.ack.acked_seq && a.ack.result == b.ack.result;
    case MsgType::Nack:
      return a.nack.nacked_seq == b.nack.nacked_seq && a.nack.reason == b.nack.reason;
  }
  return false;
}

FrameView view(std::uint8_t type, const std::vector<std::uint8_t>& payload) {
  return FrameView{type, 0, payload.empty() ? nullptr : payload.data(),
                   static_cast<std::uint16_t>(payload.size())};
}

const std::uint8_t kChunkData[] = {0xDE, 0xAD, 0xBE, 0xEF};

struct Vector {
  const char* name;
  Message msg;
  std::uint8_t seq;
  const char* frame;
};

std::vector<Vector> vectors() {
  return {
      {"telemetry", bsn::make_telemetry(180, SensorState::Monitoring, 3605), 40,
       "A5 01 01 28 07 00 B4 00 01 15 0E 00 00 28 B8"},
      {"status", bsn::make_status(0x0100, 350, true), 1, "A5 01 02 01 05 00 00 01 5E 01 01 04 66"},
      {"set_threshold", bsn::make_set_threshold(350), 12, "A5 01 10 0C 02 00 5E 01 F9 08"},
      {"fan", bsn::make_fan(true), 13, "A5 01 11 0D 01 00 01 2C FB"},
      {"silence", bsn::make_silence_alarm(), 14, "A5 01 12 0E 00 00 93 56"},
      {"get_log", bsn::make_get_log(), 255, "A5 01 13 FF 00 00 45 F4"},
      {"log_chunk", bsn::make_log_chunk(10, 4, kChunkData, 4), 7,
       "A5 01 20 07 08 00 0A 00 04 00 DE AD BE EF B3 33"},
      {"ack", bsn::make_ack(12), 41, "A5 01 7E 29 02 00 0C 00 5D 84"},
      {"ack_rejected_state", bsn::make_ack(12, bsn::AckResult::RejectedState), 41,
       "A5 01 7E 29 02 00 0C 01 7C 94"},
      {"ack_busy", bsn::make_ack(12, bsn::AckResult::Busy), 41, "A5 01 7E 29 02 00 0C 03 3E B4"},
      {"nack", bsn::make_nack(12, NackReason::BadCrc), 41, "A5 01 7F 29 02 00 0C 01 DC D1"},
  };
}

TEST(Messages, EncodeMatchesVectors) {
  for (const auto& v : vectors()) {
    std::array<std::uint8_t, bsn::kMaxFrameSize> out{};
    const auto r = bsn::encode_message(v.msg, v.seq, out.data(), out.size());
    ASSERT_EQ(r.status, EncodeStatus::Ok) << v.name;
    EXPECT_EQ(std::vector<std::uint8_t>(out.begin(), out.begin() + static_cast<long>(r.size)), hex(v.frame))
        << v.name;
  }
}

TEST(Messages, DecodeRoundTripsVectors) {
  for (const auto& v : vectors()) {
    const auto bytes = hex(v.frame);
    FrameView fv{};
    ASSERT_EQ(bsn::decode_frame(bytes.data(), bytes.size(), fv), bsn::DecodeStatus::Ok) << v.name;
    EXPECT_EQ(fv.seq, v.seq) << v.name;
    Message m{};
    ASSERT_EQ(bsn::decode_message(fv, m), PayloadError::Ok) << v.name;
    EXPECT_TRUE(same(m, v.msg)) << v.name;
  }
}

TEST(Messages, UnknownTypeKeepsSeqReadable) {
  // A well-formed frame with an unknown TYPE: the frame layer accepts it, the payload layer rejects it.
  std::array<std::uint8_t, bsn::kMaxFrameSize> buf{};
  const auto r = bsn::encode_frame(0x55, 9, nullptr, 0, buf.data(), buf.size());
  ASSERT_EQ(r.status, EncodeStatus::Ok);
  FrameView fv{};
  ASSERT_EQ(bsn::decode_frame(buf.data(), r.size, fv), bsn::DecodeStatus::Ok);
  Message m{};
  EXPECT_EQ(bsn::decode_message(fv, m), PayloadError::UnknownType);
  EXPECT_EQ(fv.seq, 9);
}

TEST(Messages, WrongLengthIsBadLength) {
  struct Case {
    std::uint8_t type;
    const char* payload;
  };
  const Case cases[] = {
      {0x01, "B4 00 01 15 0E 00"},
      {0x01, "B4 00 01 15 0E 00 00 00"},
      {0x02, "00 01 5E 01"},
      {0x02, "00 01 5E 01 01 00"},
      {0x10, "5E"},
      {0x10, "5E 01 00"},
      {0x11, ""},
      {0x11, "01 01"},
      {0x12, "00"},
      {0x13, "00"},
      {0x20, ""},
      {0x20, "0A 00 04"},
      {0x7E, ""},
      {0x7E, "0C"},
      {0x7E, "0C 00 00"},
      {0x7F, "0C"},
      {0x7F, "0C 01 00"},
  };
  for (const auto& c : cases) {
    Message m{};
    EXPECT_EQ(bsn::decode_message(view(c.type, hex(c.payload)), m), PayloadError::BadLength)
        << "type " << static_cast<int>(c.type) << " payload " << c.payload;
  }
}

TEST(Messages, InvalidValuesRejectedOnDecode) {
  struct Case {
    std::uint8_t type;
    const char* payload;
  };
  const Case cases[] = {
      {0x01, "B4 00 05 15 0E 00 00"},     // state = 5
      {0x02, "00 01 5E 01 02"},           // fan_on = 2
      {0x11, "02"},                       // on = 2
      {0x7E, "0C 04"},                    // ACK result 4
      {0x7E, "0C FF"},                    // ACK result 255
      {0x7F, "0C 00"},                    // reason 0
      {0x7F, "0C 06"},                    // reason 6
      {0x20, "0A 00 08 00 01 02 03 04"},  // offset 8 + 4 > 10
      {0x20, "00 00 01 00 AA"},           // total 0, one byte
  };
  for (const auto& c : cases) {
    Message m{};
    EXPECT_EQ(bsn::decode_message(view(c.type, hex(c.payload)), m), PayloadError::InvalidValue)
        << "type " << static_cast<int>(c.type) << " payload " << c.payload;
  }
}

TEST(Messages, EmptyLogChunkOk) {
  Message m{};
  ASSERT_EQ(bsn::decode_message(view(0x20, hex("00 00 00 00")), m), PayloadError::Ok);
  EXPECT_EQ(m.log_chunk.data_len, 0);
  EXPECT_EQ(m.log_chunk.total_len, 0);

  ASSERT_EQ(bsn::decode_message(view(0x20, hex("0A 00 0A 00")), m), PayloadError::Ok);  // offset == total
  EXPECT_EQ(m.log_chunk.data_len, 0);

  std::array<std::uint8_t, bsn::kMaxFrameSize> out{};
  const auto r = bsn::encode_message(bsn::make_log_chunk(0, 0, nullptr, 0), 3, out.data(), out.size());
  ASSERT_EQ(r.status, EncodeStatus::Ok);
  EXPECT_EQ(r.size, bsn::kFrameOverhead + 4);
}

TEST(Messages, LogChunkMaxPayloadRoundTrips) {
  std::array<std::uint8_t, bsn::kMaxPayload - 4> data{};
  for (std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<std::uint8_t>(i * 7U);
  const Message msg = bsn::make_log_chunk(1000, 100, data.data(), static_cast<std::uint16_t>(data.size()));
  std::array<std::uint8_t, bsn::kMaxFrameSize> out{};
  const auto r = bsn::encode_message(msg, 1, out.data(), out.size());
  ASSERT_EQ(r.status, EncodeStatus::Ok);
  EXPECT_EQ(r.size, bsn::kMaxFrameSize);
  FrameView fv{};
  ASSERT_EQ(bsn::decode_frame(out.data(), r.size, fv), bsn::DecodeStatus::Ok);
  Message m{};
  ASSERT_EQ(bsn::decode_message(fv, m), PayloadError::Ok);
  EXPECT_TRUE(same(m, msg));
}

TEST(Messages, EncodeRejectsInvalidValues) {
  std::array<std::uint8_t, bsn::kMaxFrameSize> out{};
  const auto enc = [&](const Message& m) { return bsn::encode_message(m, 1, out.data(), out.size()); };

  EXPECT_EQ(enc(bsn::make_telemetry(1, static_cast<SensorState>(5), 1)).status, EncodeStatus::InvalidValue);
  EXPECT_EQ(enc(bsn::make_nack(1, static_cast<NackReason>(0))).status, EncodeStatus::InvalidValue);
  EXPECT_EQ(enc(bsn::make_nack(1, static_cast<NackReason>(6))).status, EncodeStatus::InvalidValue);
  EXPECT_EQ(enc(bsn::make_ack(1, static_cast<bsn::AckResult>(4))).status, EncodeStatus::InvalidValue);
  EXPECT_EQ(enc(bsn::make_log_chunk(10, 8, kChunkData, 4)).status, EncodeStatus::InvalidValue);
  EXPECT_EQ(enc(bsn::make_log_chunk(10, 0, nullptr, 4)).status, EncodeStatus::InvalidValue);

  Message bad{};
  bad.type = static_cast<MsgType>(0x55);
  EXPECT_EQ(enc(bad).status, EncodeStatus::InvalidValue);
}

TEST(Messages, EncodeLogChunkTooLarge) {
  std::array<std::uint8_t, 600> data{};
  const auto m = bsn::make_log_chunk(1000, 0, data.data(), static_cast<std::uint16_t>(bsn::kMaxPayload - 3));
  std::array<std::uint8_t, bsn::kMaxFrameSize + 8> out{};
  EXPECT_EQ(bsn::encode_message(m, 1, out.data(), out.size()).status, EncodeStatus::PayloadTooLarge);
}

TEST(Messages, EncodeBufferTooSmall) {
  std::array<std::uint8_t, 10> out{};
  EXPECT_EQ(
      bsn::encode_message(bsn::make_telemetry(1, SensorState::Idle, 1), 1, out.data(), out.size()).status,
      EncodeStatus::BufferTooSmall);
}

TEST(Messages, ToNackReasonMapping) {
  EXPECT_EQ(bsn::to_nack_reason(PayloadError::UnknownType), NackReason::UnknownType);
  EXPECT_EQ(bsn::to_nack_reason(PayloadError::BadLength), NackReason::BadLength);
  EXPECT_EQ(bsn::to_nack_reason(PayloadError::InvalidValue), NackReason::InvalidValue);
}

}  // namespace
