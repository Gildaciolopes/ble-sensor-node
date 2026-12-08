// C API over DeviceNode and Endpoint + LogReceiver. No exceptions: nothing here throws, and
// allocation uses new (std::nothrow).
#include "bsn/c_api.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <new>

#include "bsn/clock.hpp"
#include "bsn/crc16.hpp"
#include "bsn/device.hpp"
#include "bsn/endpoint.hpp"
#include "bsn/event_log.hpp"
#include "bsn/format.hpp"
#include "bsn/frame.hpp"
#include "bsn/log_transfer.hpp"
#include "bsn/messages.hpp"
#include "bsn/protocol.hpp"
#include "bsn/reliable.hpp"
#include "bsn/transport.hpp"

namespace {

class CbTransport final : public bsn::Transport {
 public:
  CbTransport(bsn_write_fn fn, void* ctx) noexcept : fn_(fn), ctx_(ctx) {}
  bool write(const std::uint8_t* data, std::size_t len) noexcept override {
    return fn_ != nullptr && fn_(ctx_, data, len);
  }

 private:
  bsn_write_fn fn_;
  void* ctx_;
};

class CbClock final : public bsn::Clock {
 public:
  CbClock(bsn_now_fn fn, void* ctx) noexcept : fn_(fn), ctx_(ctx) {}
  std::uint32_t now_ms() const noexcept override { return fn_ != nullptr ? fn_(ctx_) : 0U; }

 private:
  bsn_now_fn fn_;
  void* ctx_;
};

}  // namespace

struct bsn_device {
  bsn_device(const bsn::DeviceConfig& cfg, bsn_write_fn write, bsn_now_fn now, void* ctx) noexcept
      : transport(write, ctx), clock(now, ctx), node(transport, clock, cfg) {}
  // Declaration order: the node refers to the adapters.
  CbTransport transport;
  CbClock clock;
  bsn::DeviceNode node;
};

struct bsn_client final : private bsn::MessageHandler, private bsn::SenderListener {
  bsn_client(const bsn_client_callbacks& callbacks, const bsn::ReliableConfig& cfg) noexcept
      : cb(callbacks),
        transport(callbacks.write, callbacks.ctx),
        clock(callbacks.now, callbacks.ctx),
        receiver(log_buffer.data(), log_buffer.size()),
        endpoint(transport, clock, *this, *this, cfg) {}

  bsn_status send(const bsn::Message& msg, std::uint8_t* seq_out) noexcept {
    const std::uint8_t seq = endpoint.sender().next_seq();
    switch (endpoint.send_reliable(msg)) {
      case bsn::SendResult::Ok:
        if (seq_out != nullptr) *seq_out = seq;
        return BSN_OK;
      case bsn::SendResult::Busy:
        return BSN_ERR_BUSY;
      default:
        return BSN_ERR_INVALID;
    }
  }

  bsn_status request_log(std::uint8_t* seq_out) noexcept {
    if (log_pending || endpoint.sender().state() != bsn::SenderState::Idle) return BSN_ERR_BUSY;
    receiver.begin();
    log_pending = true;
    log_seq = endpoint.sender().next_seq();
    const bsn_status st = send(bsn::make_get_log(), seq_out);
    if (st != BSN_OK) log_pending = false;
    return st;
  }

  // Fires on_log at most once per request.
  void finish_log(bsn_log_result result) noexcept {
    if (!log_pending) return;
    log_pending = false;
    if (cb.on_log == nullptr) return;
    const std::size_t len = result == BSN_LOG_COMPLETE ? receiver.size() : 0U;
    cb.on_log(cb.ctx, result, len > 0 ? log_buffer.data() : nullptr, len);
  }

  bsn_client_callbacks cb;
  std::array<std::uint8_t, bsn::EventLog::kMaxBytes> log_buffer{};
  CbTransport transport;
  CbClock clock;
  bsn::LogReceiver receiver;
  bool log_pending = false;
  std::uint8_t log_seq = 0;
  bsn::Endpoint endpoint;

 private:
  void on_message(std::uint8_t seq, const bsn::Message& msg) override {
    switch (msg.type) {
      case bsn::MsgType::Telemetry:
        if (cb.on_telemetry != nullptr) {
          cb.on_telemetry(cb.ctx, seq, msg.telemetry.ppm, static_cast<std::uint8_t>(msg.telemetry.state),
                          msg.telemetry.uptime_s);
        }
        break;
      case bsn::MsgType::Status:
        if (cb.on_status != nullptr) {
          cb.on_status(cb.ctx, msg.status.fw_version, msg.status.threshold_ppm, msg.status.fan_on);
        }
        break;
      case bsn::MsgType::LogChunk:
        if (!log_pending) break;
        switch (receiver.on_chunk(msg.log_chunk)) {
          case bsn::LogReceiver::Result::Complete:
            finish_log(BSN_LOG_COMPLETE);
            break;
          case bsn::LogReceiver::Result::TooLarge:
            finish_log(BSN_LOG_TOO_LARGE);
            break;
          case bsn::LogReceiver::Result::Failed:
            finish_log(BSN_LOG_FAILED);
            break;
          default:
            break;
        }
        break;
      default:
        break;
    }
  }

  void on_outcome(std::uint8_t seq, bsn::TransferOutcome outcome) override {
    const bool delivered = outcome == bsn::TransferOutcome::Delivered;
    if (cb.on_command_outcome != nullptr) cb.on_command_outcome(cb.ctx, seq, delivered);
    if (!delivered && log_pending && seq == log_seq) finish_log(BSN_LOG_FAILED);
  }
};

extern "C" {

const char* bsn_version(void) { return "0.4.0"; }

uint16_t bsn_crc16(const uint8_t* data, size_t len) {
  if (data == nullptr) return bsn::kCrc16Init;
  return bsn::crc16(data, len);
}

size_t bsn_format_frame(const uint8_t* frame, size_t len, char* out, size_t cap) {
  if (frame == nullptr) return 0;
  bsn::FrameView view{};
  if (bsn::decode_frame(frame, len, view) != bsn::DecodeStatus::Ok) return 0;
  return bsn::format_frame(view, cap > 0 ? out : nullptr, out != nullptr ? cap : 0);
}

void bsn_device_config_default(bsn_device_config* cfg) {
  if (cfg == nullptr) return;
  const bsn::DeviceConfig d{};
  cfg->threshold_ppm = d.sensor.threshold_ppm;
  cfg->hysteresis_ppm = d.sensor.hysteresis_ppm;
  cfg->warmup_ms = d.sensor.warmup_ms;
  cfg->auto_vent_ms = d.sensor.auto_vent_ms;
  cfg->cooldown_ms = d.sensor.cooldown_ms;
  cfg->telemetry_ms = d.telemetry_ms;
  cfg->timeout_ms = d.reliable.timeout_ms;
  cfg->max_retries = d.reliable.max_retries;
  cfg->fw_version = d.fw_version;
}

bsn_device* bsn_device_create(const bsn_device_config* cfg, bsn_write_fn write, bsn_now_fn now, void* ctx) {
  if (write == nullptr || now == nullptr) return nullptr;
  bsn::DeviceConfig dc{};
  if (cfg != nullptr) {
    dc.sensor.threshold_ppm = cfg->threshold_ppm;
    dc.sensor.hysteresis_ppm = cfg->hysteresis_ppm;
    dc.sensor.warmup_ms = cfg->warmup_ms;
    dc.sensor.auto_vent_ms = cfg->auto_vent_ms;
    dc.sensor.cooldown_ms = cfg->cooldown_ms;
    dc.telemetry_ms = cfg->telemetry_ms;
    dc.reliable.timeout_ms = cfg->timeout_ms;
    dc.reliable.max_retries = cfg->max_retries;
    dc.fw_version = cfg->fw_version;
  }
  return new (std::nothrow) bsn_device(dc, write, now, ctx);
}

void bsn_device_destroy(bsn_device* d) { delete d; }

bsn_status bsn_device_on_bytes(bsn_device* d, const uint8_t* data, size_t len) {
  if (d == nullptr || (data == nullptr && len > 0)) return BSN_ERR_NULL;
  if (len > 0) d->node.on_bytes(data, len);
  return BSN_OK;
}

bsn_status bsn_device_set_reading(bsn_device* d, uint16_t ppm) {
  if (d == nullptr) return BSN_ERR_NULL;
  d->node.set_reading(ppm);
  return BSN_OK;
}

bsn_status bsn_device_poll(bsn_device* d) {
  if (d == nullptr) return BSN_ERR_NULL;
  d->node.poll();
  return BSN_OK;
}

bsn_status bsn_device_set_att_mtu(bsn_device* d, uint16_t att_mtu) {
  if (d == nullptr) return BSN_ERR_NULL;
  d->node.set_att_mtu(att_mtu);
  return BSN_OK;
}

bsn_status bsn_device_on_disconnect(bsn_device* d) {
  if (d == nullptr) return BSN_ERR_NULL;
  d->node.on_disconnect();
  return BSN_OK;
}

bsn_status bsn_device_send_status(bsn_device* d) {
  if (d == nullptr) return BSN_ERR_NULL;
  d->node.send_status();
  return BSN_OK;
}

bsn_status bsn_device_get_state(const bsn_device* d, bsn_device_state* out) {
  if (d == nullptr || out == nullptr) return BSN_ERR_NULL;
  const bsn::SensorMachine& s = d->node.sensor();
  out->state = static_cast<std::uint8_t>(s.state());
  out->ppm = s.ppm();
  out->threshold_ppm = s.threshold();
  out->buzzer_on = s.buzzer_on();
  out->fan_on = s.fan_on();
  out->uptime_s = s.uptime_s();
  out->log_records = static_cast<std::uint32_t>(d->node.log().size());
  out->rejected_commands = s.rejected_commands();
  out->rejected_get_log = d->node.rejected_get_log();
  out->log_transfer_active = d->node.log_sender().active();
  return BSN_OK;
}

bsn_client* bsn_client_create(const bsn_client_callbacks* cb, uint32_t timeout_ms, uint8_t max_retries) {
  if (cb == nullptr || cb->write == nullptr || cb->now == nullptr) return nullptr;
  bsn::ReliableConfig rc{};
  rc.timeout_ms = timeout_ms;
  rc.max_retries = max_retries;
  return new (std::nothrow) bsn_client(*cb, rc);
}

void bsn_client_destroy(bsn_client* c) { delete c; }

bsn_status bsn_client_on_bytes(bsn_client* c, const uint8_t* data, size_t len) {
  if (c == nullptr || (data == nullptr && len > 0)) return BSN_ERR_NULL;
  if (len > 0) c->endpoint.on_bytes(data, len);
  return BSN_OK;
}

bsn_status bsn_client_poll(bsn_client* c) {
  if (c == nullptr) return BSN_ERR_NULL;
  c->endpoint.poll();
  return BSN_OK;
}

bsn_status bsn_client_reset(bsn_client* c) {
  if (c == nullptr) return BSN_ERR_NULL;
  c->endpoint.reset();
  c->finish_log(BSN_LOG_FAILED);
  return BSN_OK;
}

bsn_status bsn_client_link_lost(bsn_client* c) {
  if (c == nullptr) return BSN_ERR_NULL;
  c->endpoint.link_lost();
  c->finish_log(BSN_LOG_FAILED);
  return BSN_OK;
}

bsn_status bsn_client_set_threshold(bsn_client* c, uint16_t ppm, uint8_t* seq_out) {
  if (c == nullptr) return BSN_ERR_NULL;
  return c->send(bsn::make_set_threshold(ppm), seq_out);
}

bsn_status bsn_client_set_fan(bsn_client* c, bool on, uint8_t* seq_out) {
  if (c == nullptr) return BSN_ERR_NULL;
  return c->send(bsn::make_fan(on), seq_out);
}

bsn_status bsn_client_silence_alarm(bsn_client* c, uint8_t* seq_out) {
  if (c == nullptr) return BSN_ERR_NULL;
  return c->send(bsn::make_silence_alarm(), seq_out);
}

bsn_status bsn_client_request_log(bsn_client* c, uint8_t* seq_out) {
  if (c == nullptr) return BSN_ERR_NULL;
  return c->request_log(seq_out);
}

}  // extern "C"
