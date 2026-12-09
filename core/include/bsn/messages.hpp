#pragma once

#include <cstddef>
#include <cstdint>

#include "bsn/frame.hpp"
#include "bsn/protocol.hpp"

namespace bsn {

struct Telemetry {
  std::uint16_t ppm;
  SensorState state;
  std::uint32_t uptime_s;
};
struct Status {
  std::uint16_t fw_version;
  std::uint16_t threshold_ppm;
  bool fan_on;
};
struct CmdSetThreshold {
  std::uint16_t threshold_ppm;
};
struct CmdFan {
  bool on;
};
struct CmdSilenceAlarm {};
struct CmdGetLog {};
struct LogChunk {
  std::uint16_t total_len;
  std::uint16_t offset;
  const std::uint8_t* data;  // non-owning; nullptr allowed when data_len == 0
  std::uint16_t data_len;
};
struct Ack {
  std::uint8_t acked_seq;
  AckResult result;
};
struct Nack {
  std::uint8_t nacked_seq;
  NackReason reason;
};

/// Exactly one payload, selected by `type`. `Message m{};` zero-initializes everything.
struct Message {
  MsgType type;
  union {
    Telemetry telemetry;
    Status status;
    CmdSetThreshold set_threshold;
    CmdFan fan;
    CmdSilenceAlarm silence_alarm;
    CmdGetLog get_log;
    LogChunk log_chunk;
    Ack ack;
    Nack nack;
  };
};

enum class PayloadError : std::uint8_t { Ok, UnknownType, BadLength, InvalidValue };

/// Maps UnknownType/BadLength/InvalidValue to the NACK reason codes. Precondition: e != Ok.
NackReason to_nack_reason(PayloadError e) noexcept;

/// Validates fields (same rules as decode) and encodes a full frame.
EncodeResult encode_message(const Message& msg, std::uint8_t seq, std::uint8_t* out,
                            std::size_t cap) noexcept;

/// Interprets a frame's payload. On error `out` is unspecified.
/// `out.log_chunk.data` points into `frame.payload`.
PayloadError decode_message(const FrameView& frame, Message& out) noexcept;

inline Message make_telemetry(std::uint16_t ppm, SensorState state, std::uint32_t uptime_s) noexcept {
  Message m{};
  m.type = MsgType::Telemetry;
  m.telemetry = Telemetry{ppm, state, uptime_s};
  return m;
}
inline Message make_status(std::uint16_t fw_version, std::uint16_t threshold_ppm, bool fan_on) noexcept {
  Message m{};
  m.type = MsgType::Status;
  m.status = Status{fw_version, threshold_ppm, fan_on};
  return m;
}
inline Message make_set_threshold(std::uint16_t threshold_ppm) noexcept {
  Message m{};
  m.type = MsgType::CmdSetThreshold;
  m.set_threshold = CmdSetThreshold{threshold_ppm};
  return m;
}
inline Message make_fan(bool on) noexcept {
  Message m{};
  m.type = MsgType::CmdFan;
  m.fan = CmdFan{on};
  return m;
}
inline Message make_silence_alarm() noexcept {
  Message m{};
  m.type = MsgType::CmdSilenceAlarm;
  return m;
}
inline Message make_get_log() noexcept {
  Message m{};
  m.type = MsgType::CmdGetLog;
  return m;
}
inline Message make_log_chunk(std::uint16_t total_len, std::uint16_t offset, const std::uint8_t* data,
                              std::uint16_t data_len) noexcept {
  Message m{};
  m.type = MsgType::LogChunk;
  m.log_chunk = LogChunk{total_len, offset, data, data_len};
  return m;
}
inline Message make_ack(std::uint8_t acked_seq, AckResult result = AckResult::Ok) noexcept {
  Message m{};
  m.type = MsgType::Ack;
  m.ack = Ack{acked_seq, result};
  return m;
}
inline Message make_nack(std::uint8_t nacked_seq, NackReason reason) noexcept {
  Message m{};
  m.type = MsgType::Nack;
  m.nack = Nack{nacked_seq, reason};
  return m;
}

}  // namespace bsn
