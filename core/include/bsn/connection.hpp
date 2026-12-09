#pragma once

#include <cstdint>

#include "bsn/clock.hpp"

namespace bsn {

enum class ConnState : std::uint8_t { Idle, Scanning, Connecting, Discovering, Ready, ReconnectWait };

enum class ConnEvent : std::uint8_t {
  UserConnect,
  UserDisconnect,
  DeviceFound,
  Connected,
  ConnectFailed,
  DiscoveryDone,
  DiscoveryFailed,
  LinkLost,
  BluetoothOff
};

/// Bitmask of things the platform must do, in this order: StopScan, CancelConnection, StartScan,
/// Connect, Discover. ResetSession = new link (call client reset); LinkDown = link lost (call
/// client link_lost).
enum ConnAction : std::uint8_t {
  kActNone = 0,
  kActStopScan = 1,
  kActCancelConnection = 2,
  kActStartScan = 4,
  kActConnect = 8,
  kActDiscover = 16,
  kActResetSession = 32,
  kActLinkDown = 64
};

struct ConnConfig {
  std::uint32_t scan_timeout_ms = 10'000;
  std::uint32_t connect_timeout_ms = 10'000;
  std::uint32_t discovery_timeout_ms = 10'000;
  std::uint32_t backoff_initial_ms = 1'000;
  std::uint32_t backoff_max_ms = 30'000;
};

/// Central-side connection state machine (docs/state-machines.md, "Connection"). Pure logic: no
/// I/O, no heap, time is passed in. `poll` performs at most one transition.
class ConnectionMachine {
 public:
  explicit ConnectionMachine(const ConnConfig& cfg = {}) noexcept : cfg_(cfg) {}

  /// Returns ConnAction bits. An event not allowed in the current state is counted and ignored.
  std::uint8_t on_event(ConnEvent e, std::uint32_t now_ms) noexcept;
  /// Timeouts and backoff expiry.
  std::uint8_t poll(std::uint32_t now_ms) noexcept;

  ConnState state() const noexcept { return state_; }
  /// Failed attempts since the last READY (0 when READY or IDLE).
  std::uint32_t attempt() const noexcept { return attempt_; }
  /// Milliseconds until the next scan in RECONNECT_WAIT, else 0.
  std::uint32_t retry_in_ms(std::uint32_t now_ms) const noexcept;
  std::uint32_t rejected_events() const noexcept { return rejected_; }

 private:
  std::uint8_t reject() noexcept;
  std::uint8_t enter(ConnState s, std::uint32_t now_ms) noexcept;
  std::uint8_t enter_wait(std::uint32_t now_ms) noexcept;

  ConnConfig cfg_;
  ConnState state_ = ConnState::Idle;
  std::uint32_t attempt_ = 0;
  std::uint32_t deadline_ms_ = 0;  // timeout / retry time of the current state
  std::uint32_t rejected_ = 0;
};

}  // namespace bsn
