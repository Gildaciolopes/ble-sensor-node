#pragma once

#include <cstddef>
#include <cstdint>

#include "bsn/clock.hpp"
#include "bsn/endpoint.hpp"
#include "bsn/event_log.hpp"
#include "bsn/log_transfer.hpp"
#include "bsn/messages.hpp"
#include "bsn/reliable.hpp"
#include "bsn/sensor.hpp"
#include "bsn/transport.hpp"

namespace bsn {

struct DeviceConfig {
  SensorConfig sensor{};
  ReliableConfig reliable{};
  std::uint32_t telemetry_ms = 1'000;
  std::uint16_t fw_version = 0x0001;
};

/// The device side of the protocol: event log, sensor machine, log sender and endpoint wired
/// together. Platform-independent; the caller supplies the transport, the clock and the readings.
/// Not re-entrant: do not call on_bytes() from inside a transport write.
class DeviceNode final : private MessageHandler, private SenderListener {
 public:
  DeviceNode(Transport& t, const Clock& c, DeviceConfig cfg = {}) noexcept;

  /// Bytes received from the link (any piece size).
  void on_bytes(const std::uint8_t* data, std::size_t len) noexcept;
  /// New sensor reading; forwarded to SensorMachine::update.
  void set_reading(std::uint16_t ppm) noexcept;
  /// Sensor tick, endpoint poll, log pump and telemetry. Call regularly.
  void poll() noexcept;
  /// ATT_MTU of the current connection; defaults to kUartAttMtu.
  void set_att_mtu(std::uint16_t att_mtu) noexcept { att_mtu_ = att_mtu; }
  /// Sends STATUS (fw_version, threshold, fan_on).
  void send_status() noexcept;
  /// Connection lost or replaced: resets the endpoint and drops any log transfer.
  void on_disconnect() noexcept;

  const SensorMachine& sensor() const noexcept { return sensor_; }
  const EventLog& log() const noexcept { return log_; }
  const Endpoint& endpoint() const noexcept { return endpoint_; }
  const LogSender& log_sender() const noexcept { return log_sender_; }
  /// CMD_GET_LOG requests refused because a transfer was already active.
  std::uint32_t rejected_get_log() const noexcept { return rejected_get_log_; }

 private:
  AckResult on_message(std::uint8_t seq, const Message& msg) override;
  void on_outcome(std::uint8_t seq, TransferOutcome outcome) override;

  // Declaration order matters: endpoint_ is constructed last and refers to the others.
  DeviceConfig cfg_;
  const Clock& clock_;
  EventLog log_;
  SensorMachine sensor_;
  LogSender log_sender_;
  Endpoint endpoint_;
  std::uint16_t att_mtu_ = kUartAttMtu;
  bool chunk_in_flight_ = false;  // the reliable frame in flight is a LOG_CHUNK
  std::uint32_t next_telemetry_ms_;
  std::uint32_t rejected_get_log_ = 0;
};

}  // namespace bsn
