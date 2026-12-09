#include "bsn/connection.hpp"

namespace bsn {

std::uint8_t ConnectionMachine::reject() noexcept {
  ++rejected_;
  return kActNone;
}

std::uint8_t ConnectionMachine::enter(ConnState s, std::uint32_t now_ms) noexcept {
  state_ = s;
  switch (s) {
    case ConnState::Scanning:
      deadline_ms_ = now_ms + cfg_.scan_timeout_ms;
      break;
    case ConnState::Connecting:
      deadline_ms_ = now_ms + cfg_.connect_timeout_ms;
      break;
    case ConnState::Discovering:
      deadline_ms_ = now_ms + cfg_.discovery_timeout_ms;
      break;
    case ConnState::Idle:
    case ConnState::Ready:
      attempt_ = 0;
      deadline_ms_ = now_ms;
      break;
    case ConnState::ReconnectWait:
      break;  // see enter_wait
  }
  return kActNone;
}

std::uint8_t ConnectionMachine::enter_wait(std::uint32_t now_ms) noexcept {
  ++attempt_;
  std::uint32_t wait = cfg_.backoff_initial_ms;
  for (std::uint32_t i = 1; i < attempt_ && wait < cfg_.backoff_max_ms; ++i) {
    wait = wait > cfg_.backoff_max_ms / 2U ? cfg_.backoff_max_ms : wait * 2U;
  }
  if (wait > cfg_.backoff_max_ms) wait = cfg_.backoff_max_ms;
  enter(ConnState::ReconnectWait, now_ms);
  deadline_ms_ = now_ms + wait;
  return kActNone;
}

std::uint8_t ConnectionMachine::on_event(ConnEvent e, std::uint32_t now_ms) noexcept {
  // Cancel and Bluetooth-off apply from any state except IDLE.
  if (e == ConnEvent::UserDisconnect || e == ConnEvent::BluetoothOff) {
    if (state_ == ConnState::Idle) return reject();
    const ConnState from = state_;
    std::uint8_t act = kActNone;
    if (e == ConnEvent::UserDisconnect) {
      if (from == ConnState::Scanning) act = kActStopScan;
      if (from == ConnState::Connecting || from == ConnState::Discovering || from == ConnState::Ready) {
        act = kActCancelConnection;
      }
    }
    if (from == ConnState::Ready) act = static_cast<std::uint8_t>(act | kActLinkDown);
    enter(ConnState::Idle, now_ms);
    return act;
  }
  switch (state_) {
    case ConnState::Idle:
      if (e == ConnEvent::UserConnect) {
        enter(ConnState::Scanning, now_ms);
        return kActStartScan;
      }
      break;
    case ConnState::Scanning:
      if (e == ConnEvent::DeviceFound) {
        enter(ConnState::Connecting, now_ms);
        return kActStopScan | kActConnect;
      }
      break;
    case ConnState::Connecting:
      if (e == ConnEvent::Connected) {
        enter(ConnState::Discovering, now_ms);
        return kActDiscover;
      }
      if (e == ConnEvent::ConnectFailed || e == ConnEvent::LinkLost) {
        enter_wait(now_ms);
        return kActCancelConnection;
      }
      break;
    case ConnState::Discovering:
      if (e == ConnEvent::DiscoveryDone) {
        enter(ConnState::Ready, now_ms);
        return kActResetSession;
      }
      if (e == ConnEvent::DiscoveryFailed || e == ConnEvent::LinkLost) {
        enter_wait(now_ms);
        return kActCancelConnection;
      }
      break;
    case ConnState::Ready:
      if (e == ConnEvent::LinkLost) {
        enter_wait(now_ms);
        return kActLinkDown;
      }
      break;
    case ConnState::ReconnectWait:
      break;
  }
  return reject();
}

std::uint8_t ConnectionMachine::poll(std::uint32_t now_ms) noexcept {
  switch (state_) {
    case ConnState::Scanning:
      if (!time_reached(now_ms, deadline_ms_)) break;
      if (attempt_ == 0) {
        enter(ConnState::Idle, now_ms);
      } else {
        enter_wait(now_ms);
      }
      return kActStopScan;
    case ConnState::Connecting:
    case ConnState::Discovering:
      if (!time_reached(now_ms, deadline_ms_)) break;
      enter_wait(now_ms);
      return kActCancelConnection;
    case ConnState::ReconnectWait:
      if (!time_reached(now_ms, deadline_ms_)) break;
      enter(ConnState::Scanning, now_ms);
      return kActStartScan;
    case ConnState::Idle:
    case ConnState::Ready:
      break;
  }
  return kActNone;
}

std::uint32_t ConnectionMachine::retry_in_ms(std::uint32_t now_ms) const noexcept {
  if (state_ != ConnState::ReconnectWait || time_reached(now_ms, deadline_ms_)) return 0;
  return deadline_ms_ - now_ms;
}

}  // namespace bsn
