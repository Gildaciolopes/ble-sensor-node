#include "bsn/format.hpp"

#include "bsn/messages.hpp"
#include "bsn/protocol.hpp"

namespace bsn {

namespace {

/// snprintf-like appender: always counts, stores only while there is room for the NUL.
class Appender {
 public:
  Appender(char* out, std::size_t cap) noexcept : out_(out), cap_(cap) {}

  void put(char c) noexcept {
    if (out_ != nullptr && len_ + 1 < cap_) {
      out_[len_] = c;
    }
    ++len_;
  }

  void str(const char* s) noexcept {
    for (; *s != '\0'; ++s) {
      put(*s);
    }
  }

  void dec(std::uint32_t v) noexcept {
    char digits[10];
    std::size_t n = 0;
    do {
      digits[n++] = static_cast<char>('0' + v % 10U);
      v /= 10U;
    } while (v != 0U);
    while (n > 0) {
      put(digits[--n]);
    }
  }

  void hex_byte(std::uint8_t b) noexcept {
    constexpr char kDigits[] = "0123456789ABCDEF";
    put(kDigits[b >> 4U]);
    put(kDigits[b & 0x0FU]);
  }

  /// Terminates the string when the buffer has room; returns the full length.
  std::size_t finish() noexcept {
    if (out_ != nullptr && cap_ > 0) {
      out_[len_ < cap_ ? len_ : cap_ - 1] = '\0';
    }
    return len_;
  }

 private:
  char* out_;
  std::size_t cap_;
  std::size_t len_ = 0;
};

const char* state_name(SensorState s) noexcept {
  switch (s) {
    case SensorState::Idle:
      return "IDLE";
    case SensorState::Monitoring:
      return "MONITORING";
    case SensorState::Alarm:
      return "ALARM";
    case SensorState::Venting:
      return "VENTING";
    case SensorState::Cooldown:
      return "COOLDOWN";
  }
  return "?";
}

}  // namespace

const char* ack_result_name(AckResult r) noexcept {
  switch (r) {
    case AckResult::Ok:
      return "OK";
    case AckResult::RejectedState:
      return "REJECTED_STATE";
    case AckResult::RejectedValue:
      return "REJECTED_VALUE";
    case AckResult::Busy:
      return "BUSY";
  }
  return "?";
}

namespace {

const char* nack_reason_name(NackReason r) noexcept {
  switch (r) {
    case NackReason::BadCrc:
      return "BAD_CRC";
    case NackReason::UnknownType:
      return "UNKNOWN_TYPE";
    case NackReason::BadLength:
      return "BAD_LENGTH";
    case NackReason::InvalidValue:
      return "INVALID_VALUE";
    case NackReason::Busy:
      return "BUSY";
  }
  return "?";
}

/// Line prefix of a known type ("CMD FAN"); nullptr for unknown types.
const char* type_name(std::uint8_t type) noexcept {
  switch (type) {
    case static_cast<std::uint8_t>(MsgType::Telemetry):
      return "TELEMETRY";
    case static_cast<std::uint8_t>(MsgType::Status):
      return "STATUS";
    case static_cast<std::uint8_t>(MsgType::CmdSetThreshold):
      return "CMD SET_THRESHOLD";
    case static_cast<std::uint8_t>(MsgType::CmdFan):
      return "CMD FAN";
    case static_cast<std::uint8_t>(MsgType::CmdSilenceAlarm):
      return "CMD SILENCE_ALARM";
    case static_cast<std::uint8_t>(MsgType::CmdGetLog):
      return "CMD GET_LOG";
    case static_cast<std::uint8_t>(MsgType::LogChunk):
      return "LOG_CHUNK";
    case static_cast<std::uint8_t>(MsgType::Ack):
      return "ACK";
    case static_cast<std::uint8_t>(MsgType::Nack):
      return "NACK";
    default:
      return nullptr;
  }
}

void field(Appender& a, const char* name, std::uint32_t value) noexcept {
  a.put(' ');
  a.str(name);
  a.put('=');
  a.dec(value);
}

void field_text(Appender& a, const char* name, const char* value) noexcept {
  a.put(' ');
  a.str(name);
  a.put('=');
  a.str(value);
}

}  // namespace

const char* reject_reason_name(RejectReason reason) noexcept {
  switch (reason) {
    case RejectReason::BadVersion:
      return "BAD_VERSION";
    case RejectReason::BadLength:
      return "BAD_LENGTH";
    case RejectReason::BadCrc:
      return "BAD_CRC";
  }
  return "?";
}

std::size_t format_frame(const FrameView& frame, char* out, std::size_t cap) noexcept {
  Appender a(out, cap);
  Message m{};
  const PayloadError err = decode_message(frame, m);

  if (err == PayloadError::UnknownType) {
    a.str("UNKNOWN type=0x");
    a.hex_byte(frame.type);
    field(a, "seq", frame.seq);
    field(a, "len", frame.len);
    a.str(" crc=OK");
    return a.finish();
  }

  a.str(type_name(frame.type));
  field(a, "seq", frame.seq);

  if (err != PayloadError::Ok) {
    a.str(" payload=INVALID(");
    a.str(err == PayloadError::BadLength ? "BAD_LENGTH" : "INVALID_VALUE");
    a.put(')');
    a.str(" crc=OK");
    return a.finish();
  }

  switch (m.type) {
    case MsgType::Telemetry:
      field(a, "ppm", m.telemetry.ppm);
      field_text(a, "state", state_name(m.telemetry.state));
      a.str(" uptime=");
      a.dec(m.telemetry.uptime_s);
      a.put('s');
      break;
    case MsgType::Status:
      a.str(" fw=");
      a.dec(m.status.fw_version >> 8U);
      a.put('.');
      a.dec(m.status.fw_version & 0xFFU);
      a.str(" threshold=");
      a.dec(m.status.threshold_ppm);
      a.str("ppm");
      field_text(a, "fan", m.status.fan_on ? "ON" : "OFF");
      break;
    case MsgType::CmdSetThreshold:
      a.str(" value=");
      a.dec(m.set_threshold.threshold_ppm);
      a.str("ppm");
      break;
    case MsgType::CmdFan:
      field(a, "on", m.fan.on ? 1U : 0U);
      break;
    case MsgType::CmdSilenceAlarm:
    case MsgType::CmdGetLog:
      break;
    case MsgType::LogChunk:
      field(a, "total", m.log_chunk.total_len);
      field(a, "offset", m.log_chunk.offset);
      field(a, "len", m.log_chunk.data_len);
      a.str(" data=");
      for (std::uint16_t i = 0; i < m.log_chunk.data_len; ++i) {
        a.hex_byte(m.log_chunk.data[i]);
      }
      break;
    case MsgType::Ack:
      field(a, "acked", m.ack.acked_seq);
      field_text(a, "result", ack_result_name(m.ack.result));
      break;
    case MsgType::Nack:
      field(a, "nacked", m.nack.nacked_seq);
      field_text(a, "reason", nack_reason_name(m.nack.reason));
      break;
  }
  a.str(" crc=OK");
  return a.finish();
}

}  // namespace bsn
