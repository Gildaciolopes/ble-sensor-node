#pragma once

#include <cstddef>
#include <cstdint>

namespace bsn {

inline constexpr std::uint8_t kSof = 0xA5;
inline constexpr std::uint8_t kVersion = 0x01;
inline constexpr std::size_t kHeaderSize = 6;
inline constexpr std::size_t kCrcSize = 2;
inline constexpr std::size_t kFrameOverhead = kHeaderSize + kCrcSize;  // 8
inline constexpr std::size_t kMaxPayload = 506;                        // 517 - 3 - 8
inline constexpr std::size_t kMaxFrameSize = kMaxPayload + kFrameOverhead;

enum class MsgType : std::uint8_t {
  Telemetry = 0x01,
  Status = 0x02,
  CmdSetThreshold = 0x10,
  CmdFan = 0x11,
  CmdSilenceAlarm = 0x12,
  CmdGetLog = 0x13,
  LogChunk = 0x20,
  Ack = 0x7E,
  Nack = 0x7F
};

enum class NackReason : std::uint8_t {
  BadCrc = 0x01,
  UnknownType = 0x02,
  BadLength = 0x03,
  InvalidValue = 0x04,
  Busy = 0x05
};

/// What the receiver did with a delivered, valid reliable frame (second byte of ACK).
enum class AckResult : std::uint8_t {
  Ok = 0x00,             // applied (also every LOG_CHUNK and a GET_LOG that starts a transfer)
  RejectedState = 0x01,  // not allowed in the current sensor state
  RejectedValue = 0x02,  // a value the device never accepts
  Busy = 0x03            // GET_LOG while a log transfer is running
};

enum class SensorState : std::uint8_t { Idle = 0, Monitoring = 1, Alarm = 2, Venting = 3, Cooldown = 4 };

/// True when `type` is one of the MsgType values.
inline bool is_known_type(std::uint8_t type) noexcept {
  switch (type) {
    case static_cast<std::uint8_t>(MsgType::Telemetry):
    case static_cast<std::uint8_t>(MsgType::Status):
    case static_cast<std::uint8_t>(MsgType::CmdSetThreshold):
    case static_cast<std::uint8_t>(MsgType::CmdFan):
    case static_cast<std::uint8_t>(MsgType::CmdSilenceAlarm):
    case static_cast<std::uint8_t>(MsgType::CmdGetLog):
    case static_cast<std::uint8_t>(MsgType::LogChunk):
    case static_cast<std::uint8_t>(MsgType::Ack):
    case static_cast<std::uint8_t>(MsgType::Nack):
      return true;
    default:
      return false;
  }
}

}  // namespace bsn
