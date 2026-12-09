#include "bsn/device.hpp"

namespace bsn {

DeviceNode::DeviceNode(Transport& t, const Clock& c, DeviceConfig cfg) noexcept
    : cfg_(cfg),
      clock_(c),
      sensor_(c, log_, cfg.sensor),
      endpoint_(t, c, *this, *this, cfg.reliable),
      next_telemetry_ms_(c.now_ms() + cfg.telemetry_ms) {}

void DeviceNode::on_bytes(const std::uint8_t* data, std::size_t len) noexcept {
  endpoint_.on_bytes(data, len);
}

void DeviceNode::set_reading(std::uint16_t ppm) noexcept { sensor_.update(ppm); }

void DeviceNode::poll() noexcept {
  sensor_.tick();
  endpoint_.poll();

  if (log_sender_.has_chunk_to_send() && endpoint_.sender().state() == SenderState::Idle) {
    if (endpoint_.send_reliable(log_sender_.next_chunk()) == SendResult::Ok) {
      chunk_in_flight_ = true;
    } else {
      log_sender_.abort();  // cannot happen with a valid chunk and an idle sender
    }
  }

  const std::uint32_t now = clock_.now_ms();
  if (time_reached(now, next_telemetry_ms_)) {
    static_cast<void>(
        endpoint_.send_unreliable(make_telemetry(sensor_.ppm(), sensor_.state(), sensor_.uptime_s())));
    next_telemetry_ms_ += cfg_.telemetry_ms;
    if (time_reached(now, next_telemetry_ms_)) {
      next_telemetry_ms_ = now + cfg_.telemetry_ms;  // fell behind: do not burst
    }
  }
}

void DeviceNode::send_status() noexcept {
  static_cast<void>(
      endpoint_.send_unreliable(make_status(cfg_.fw_version, sensor_.threshold(), sensor_.fan_on())));
}

void DeviceNode::on_disconnect() noexcept {
  // Clear the flag first so the Failed outcome reported by reset() is not forwarded.
  chunk_in_flight_ = false;
  log_sender_.abort();
  endpoint_.reset();
}

namespace {
AckResult to_ack_result(CommandResult r) noexcept {
  switch (r) {
    case CommandResult::Accepted:
      return AckResult::Ok;
    case CommandResult::RejectedState:
      return AckResult::RejectedState;
    case CommandResult::RejectedValue:
      return AckResult::RejectedValue;
  }
  return AckResult::RejectedValue;
}
}  // namespace

AckResult DeviceNode::on_message(std::uint8_t /*seq*/, const Message& msg) {
  switch (msg.type) {
    case MsgType::CmdSetThreshold:
      return to_ack_result(sensor_.set_threshold(msg.set_threshold.threshold_ppm));
    case MsgType::CmdFan:
      return to_ack_result(sensor_.fan(msg.fan.on));
    case MsgType::CmdSilenceAlarm:
      return to_ack_result(sensor_.silence_alarm());
    case MsgType::CmdGetLog:
      if (!log_sender_.start(log_, att_mtu_)) {
        ++rejected_get_log_;
        return AckResult::Busy;
      }
      return AckResult::Ok;
    default:
      return AckResult::Ok;  // the device ignores the result of the app's LOG_CHUNK ACKs
  }
}

void DeviceNode::on_outcome(std::uint8_t /*seq*/, TransferOutcome outcome) {
  if (!chunk_in_flight_) {
    return;
  }
  chunk_in_flight_ = false;
  static_cast<void>(log_sender_.on_outcome(outcome));
}

}  // namespace bsn
