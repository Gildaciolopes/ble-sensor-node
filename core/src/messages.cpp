#include "bsn/messages.hpp"

namespace bsn {

namespace {

constexpr std::uint8_t kMaxState = static_cast<std::uint8_t>(SensorState::Cooldown);
constexpr std::uint8_t kMinReason = static_cast<std::uint8_t>(NackReason::BadCrc);
constexpr std::uint8_t kMaxReason = static_cast<std::uint8_t>(NackReason::Busy);
constexpr std::uint8_t kMaxAckResult = static_cast<std::uint8_t>(AckResult::Busy);
constexpr std::size_t kLogChunkFixed = 4;

void put_u16(std::uint8_t* p, std::uint16_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v & 0xFFU);
  p[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
}

void put_u32(std::uint8_t* p, std::uint32_t v) noexcept {
  p[0] = static_cast<std::uint8_t>(v & 0xFFU);
  p[1] = static_cast<std::uint8_t>((v >> 8U) & 0xFFU);
  p[2] = static_cast<std::uint8_t>((v >> 16U) & 0xFFU);
  p[3] = static_cast<std::uint8_t>((v >> 24U) & 0xFFU);
}

std::uint16_t get_u16(const std::uint8_t* p) noexcept {
  return static_cast<std::uint16_t>(static_cast<unsigned>(p[0]) | (static_cast<unsigned>(p[1]) << 8U));
}

std::uint32_t get_u32(const std::uint8_t* p) noexcept {
  return static_cast<std::uint32_t>(p[0]) | (static_cast<std::uint32_t>(p[1]) << 8U) |
         (static_cast<std::uint32_t>(p[2]) << 16U) | (static_cast<std::uint32_t>(p[3]) << 24U);
}

bool state_valid(SensorState s) noexcept { return static_cast<std::uint8_t>(s) <= kMaxState; }

bool reason_valid(NackReason r) noexcept {
  const auto v = static_cast<std::uint8_t>(r);
  return v >= kMinReason && v <= kMaxReason;
}

bool chunk_valid(std::uint16_t total_len, std::uint16_t offset, std::size_t data_len) noexcept {
  return static_cast<std::size_t>(offset) + data_len <= static_cast<std::size_t>(total_len);
}

}  // namespace

NackReason to_nack_reason(PayloadError e) noexcept {
  switch (e) {
    case PayloadError::UnknownType:
      return NackReason::UnknownType;
    case PayloadError::BadLength:
      return NackReason::BadLength;
    case PayloadError::InvalidValue:
    case PayloadError::Ok:  // precondition violation; map conservatively
    default:
      return NackReason::InvalidValue;
  }
}

EncodeResult encode_message(const Message& msg, std::uint8_t seq, std::uint8_t* out,
                            std::size_t cap) noexcept {
  std::uint8_t payload[kMaxPayload];
  std::size_t len = 0;

  switch (msg.type) {
    case MsgType::Telemetry:
      if (!state_valid(msg.telemetry.state)) return {EncodeStatus::InvalidValue, 0};
      put_u16(payload, msg.telemetry.ppm);
      payload[2] = static_cast<std::uint8_t>(msg.telemetry.state);
      put_u32(payload + 3, msg.telemetry.uptime_s);
      len = 7;
      break;
    case MsgType::Status:
      put_u16(payload, msg.status.fw_version);
      put_u16(payload + 2, msg.status.threshold_ppm);
      payload[4] = msg.status.fan_on ? 1U : 0U;
      len = 5;
      break;
    case MsgType::CmdSetThreshold:
      put_u16(payload, msg.set_threshold.threshold_ppm);
      len = 2;
      break;
    case MsgType::CmdFan:
      payload[0] = msg.fan.on ? 1U : 0U;
      len = 1;
      break;
    case MsgType::CmdSilenceAlarm:
    case MsgType::CmdGetLog:
      break;
    case MsgType::LogChunk: {
      const LogChunk& c = msg.log_chunk;
      if (c.data == nullptr && c.data_len > 0) return {EncodeStatus::InvalidValue, 0};
      if (!chunk_valid(c.total_len, c.offset, c.data_len)) return {EncodeStatus::InvalidValue, 0};
      if (kLogChunkFixed + c.data_len > kMaxPayload) return {EncodeStatus::PayloadTooLarge, 0};
      put_u16(payload, c.total_len);
      put_u16(payload + 2, c.offset);
      for (std::size_t i = 0; i < c.data_len; ++i) payload[kLogChunkFixed + i] = c.data[i];
      len = kLogChunkFixed + c.data_len;
      break;
    }
    case MsgType::Ack:
      if (static_cast<std::uint8_t>(msg.ack.result) > kMaxAckResult) return {EncodeStatus::InvalidValue, 0};
      payload[0] = msg.ack.acked_seq;
      payload[1] = static_cast<std::uint8_t>(msg.ack.result);
      len = 2;
      break;
    case MsgType::Nack:
      if (!reason_valid(msg.nack.reason)) return {EncodeStatus::InvalidValue, 0};
      payload[0] = msg.nack.nacked_seq;
      payload[1] = static_cast<std::uint8_t>(msg.nack.reason);
      len = 2;
      break;
    default:
      return {EncodeStatus::InvalidValue, 0};
  }

  return encode_frame(static_cast<std::uint8_t>(msg.type), seq, payload, len, out, cap);
}

PayloadError decode_message(const FrameView& frame, Message& out) noexcept {
  if (!is_known_type(frame.type)) return PayloadError::UnknownType;
  const std::uint8_t* p = frame.payload;
  const std::size_t len = frame.len;
  const auto type = static_cast<MsgType>(frame.type);

  switch (type) {
    case MsgType::Telemetry:
      if (len != 7) return PayloadError::BadLength;
      if (p[2] > kMaxState) return PayloadError::InvalidValue;
      out.type = type;
      out.telemetry = Telemetry{get_u16(p), static_cast<SensorState>(p[2]), get_u32(p + 3)};
      return PayloadError::Ok;
    case MsgType::Status:
      if (len != 5) return PayloadError::BadLength;
      if (p[4] > 1U) return PayloadError::InvalidValue;
      out.type = type;
      out.status = Status{get_u16(p), get_u16(p + 2), p[4] == 1U};
      return PayloadError::Ok;
    case MsgType::CmdSetThreshold:
      if (len != 2) return PayloadError::BadLength;
      out.type = type;
      out.set_threshold = CmdSetThreshold{get_u16(p)};
      return PayloadError::Ok;
    case MsgType::CmdFan:
      if (len != 1) return PayloadError::BadLength;
      if (p[0] > 1U) return PayloadError::InvalidValue;
      out.type = type;
      out.fan = CmdFan{p[0] == 1U};
      return PayloadError::Ok;
    case MsgType::CmdSilenceAlarm:
      if (len != 0) return PayloadError::BadLength;
      out.type = type;
      out.silence_alarm = CmdSilenceAlarm{};
      return PayloadError::Ok;
    case MsgType::CmdGetLog:
      if (len != 0) return PayloadError::BadLength;
      out.type = type;
      out.get_log = CmdGetLog{};
      return PayloadError::Ok;
    case MsgType::LogChunk: {
      if (len < kLogChunkFixed) return PayloadError::BadLength;
      const std::size_t data_len = len - kLogChunkFixed;
      const std::uint16_t total_len = get_u16(p);
      const std::uint16_t offset = get_u16(p + 2);
      if (!chunk_valid(total_len, offset, data_len)) return PayloadError::InvalidValue;
      out.type = type;
      out.log_chunk = LogChunk{total_len, offset, data_len > 0 ? p + kLogChunkFixed : nullptr,
                               static_cast<std::uint16_t>(data_len)};
      return PayloadError::Ok;
    }
    case MsgType::Ack:
      if (len != 2) return PayloadError::BadLength;
      if (p[1] > kMaxAckResult) return PayloadError::InvalidValue;
      out.type = type;
      out.ack = Ack{p[0], static_cast<AckResult>(p[1])};
      return PayloadError::Ok;
    case MsgType::Nack:
      if (len != 2) return PayloadError::BadLength;
      if (p[1] < kMinReason || p[1] > kMaxReason) return PayloadError::InvalidValue;
      out.type = type;
      out.nack = Nack{p[0], static_cast<NackReason>(p[1])};
      return PayloadError::Ok;
  }
  return PayloadError::UnknownType;
}

}  // namespace bsn
