#include "bsn/connection.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

namespace {

using bsn::ConnConfig;
using bsn::ConnectionMachine;
using bsn::ConnEvent;
using bsn::ConnState;
using namespace bsn;  // ConnAction values

constexpr std::array<ConnEvent, 9> kAllEvents = {
    ConnEvent::UserConnect,     ConnEvent::UserDisconnect, ConnEvent::DeviceFound,
    ConnEvent::Connected,       ConnEvent::ConnectFailed,  ConnEvent::DiscoveryDone,
    ConnEvent::DiscoveryFailed, ConnEvent::LinkLost,       ConnEvent::BluetoothOff};

constexpr std::array<ConnState, 6> kAllStates = {ConnState::Idle,       ConnState::Scanning,
                                                 ConnState::Connecting, ConnState::Discovering,
                                                 ConnState::Ready,      ConnState::ReconnectWait};

// Drives a machine with a manual clock. Defaults: 10 s timeouts, backoff 1 s .. 30 s.
struct Rig {
  explicit Rig(std::uint32_t start = 0, ConnConfig cfg = {}) : m(cfg), now(start) {}
  std::uint8_t ev(ConnEvent e) { return m.on_event(e, now); }
  std::uint8_t advance(std::uint32_t ms) {
    now += ms;
    return m.poll(now);
  }
  void to_scanning() { ASSERT_EQ(ev(ConnEvent::UserConnect), kActStartScan); }
  void to_connecting() {
    to_scanning();
    ASSERT_EQ(ev(ConnEvent::DeviceFound), kActStopScan | kActConnect);
  }
  void to_discovering() {
    to_connecting();
    ASSERT_EQ(ev(ConnEvent::Connected), kActDiscover);
  }
  void to_ready() {
    to_discovering();
    ASSERT_EQ(ev(ConnEvent::DiscoveryDone), kActResetSession);
  }
  void to_wait() {  // from READY, attempt 1
    to_ready();
    ASSERT_EQ(ev(ConnEvent::LinkLost), kActLinkDown);
  }
  void to(ConnState s) {
    switch (s) {
      case ConnState::Idle:
        break;
      case ConnState::Scanning:
        to_scanning();
        break;
      case ConnState::Connecting:
        to_connecting();
        break;
      case ConnState::Discovering:
        to_discovering();
        break;
      case ConnState::Ready:
        to_ready();
        break;
      case ConnState::ReconnectWait:
        to_wait();
        break;
    }
    ASSERT_EQ(m.state(), s);
  }
  ConnectionMachine m;
  std::uint32_t now;
};

TEST(Connection, StartsIdle) {
  Rig r;
  EXPECT_EQ(r.m.state(), ConnState::Idle);
  EXPECT_EQ(r.m.attempt(), 0U);
  EXPECT_EQ(r.m.retry_in_ms(0), 0U);
  EXPECT_EQ(r.m.rejected_events(), 0U);
  EXPECT_EQ(r.advance(1'000'000), kActNone);
}

TEST(Connection, HappyPath) {
  Rig r;
  EXPECT_EQ(r.ev(ConnEvent::UserConnect), kActStartScan);
  EXPECT_EQ(r.m.state(), ConnState::Scanning);
  EXPECT_EQ(r.ev(ConnEvent::DeviceFound), kActStopScan | kActConnect);
  EXPECT_EQ(r.m.state(), ConnState::Connecting);
  EXPECT_EQ(r.ev(ConnEvent::Connected), kActDiscover);
  EXPECT_EQ(r.m.state(), ConnState::Discovering);
  EXPECT_EQ(r.ev(ConnEvent::DiscoveryDone), kActResetSession);
  EXPECT_EQ(r.m.state(), ConnState::Ready);
  EXPECT_EQ(r.m.rejected_events(), 0U);
}

TEST(Connection, ConnectFailedAndLinkLostWhileConnecting) {
  for (ConnEvent e : {ConnEvent::ConnectFailed, ConnEvent::LinkLost}) {
    Rig r;
    r.to_connecting();
    EXPECT_EQ(r.ev(e), kActCancelConnection);
    EXPECT_EQ(r.m.state(), ConnState::ReconnectWait);
    EXPECT_EQ(r.m.attempt(), 1U);
    EXPECT_EQ(r.m.retry_in_ms(r.now), 1'000U);
  }
}

TEST(Connection, DiscoveryFailedAndLinkLostWhileDiscovering) {
  for (ConnEvent e : {ConnEvent::DiscoveryFailed, ConnEvent::LinkLost}) {
    Rig r;
    r.to_discovering();
    EXPECT_EQ(r.ev(e), kActCancelConnection);
    EXPECT_EQ(r.m.state(), ConnState::ReconnectWait);
    EXPECT_EQ(r.m.attempt(), 1U);
  }
}

TEST(Connection, LinkLostFromReady) {
  Rig r;
  r.to_ready();
  EXPECT_EQ(r.ev(ConnEvent::LinkLost), kActLinkDown);
  EXPECT_EQ(r.m.state(), ConnState::ReconnectWait);
  EXPECT_EQ(r.m.attempt(), 1U);
}

TEST(Connection, BackoffSequenceAndCap) {
  Rig r;
  r.to_wait();
  const std::array<std::uint32_t, 7> expected = {1'000, 2'000, 4'000, 8'000, 16'000, 30'000, 30'000};
  for (std::size_t i = 0; i < expected.size(); ++i) {
    ASSERT_EQ(r.m.state(), ConnState::ReconnectWait);
    EXPECT_EQ(r.m.attempt(), i + 1U);
    EXPECT_EQ(r.m.retry_in_ms(r.now), expected[i]);
    EXPECT_EQ(r.advance(expected[i] - 1U), kActNone);  // not yet
    EXPECT_EQ(r.m.retry_in_ms(r.now), 1U);
    EXPECT_EQ(r.advance(1), kActStartScan);
    ASSERT_EQ(r.m.state(), ConnState::Scanning);
    EXPECT_EQ(r.m.attempt(), i + 1U);  // unchanged by the retry itself
    EXPECT_EQ(r.ev(ConnEvent::DeviceFound), kActStopScan | kActConnect);
    EXPECT_EQ(r.ev(ConnEvent::ConnectFailed), kActCancelConnection);
  }
  EXPECT_EQ(r.m.attempt(), 8U);
  EXPECT_EQ(r.m.retry_in_ms(r.now), 30'000U);
}

TEST(Connection, RetryInDecreasesAndIsZeroOutsideWait) {
  Rig r;
  r.to_wait();
  EXPECT_EQ(r.m.retry_in_ms(r.now), 1'000U);
  EXPECT_EQ(r.m.retry_in_ms(r.now + 400), 600U);
  EXPECT_EQ(r.m.retry_in_ms(r.now + 1'000), 0U);
  EXPECT_EQ(r.m.retry_in_ms(r.now + 5'000), 0U);
  r.advance(1'000);
  EXPECT_EQ(r.m.state(), ConnState::Scanning);
  EXPECT_EQ(r.m.retry_in_ms(r.now), 0U);
}

TEST(Connection, AttemptResetsOnReady) {
  Rig r;
  r.to_wait();
  r.advance(1'000);
  r.ev(ConnEvent::DeviceFound);
  r.ev(ConnEvent::ConnectFailed);
  EXPECT_EQ(r.m.attempt(), 2U);
  r.advance(2'000);
  r.ev(ConnEvent::DeviceFound);
  r.ev(ConnEvent::Connected);
  EXPECT_EQ(r.m.attempt(), 2U);
  r.ev(ConnEvent::DiscoveryDone);
  EXPECT_EQ(r.m.state(), ConnState::Ready);
  EXPECT_EQ(r.m.attempt(), 0U);
  r.ev(ConnEvent::LinkLost);
  EXPECT_EQ(r.m.retry_in_ms(r.now), 1'000U);  // sequence restarted
}

TEST(Connection, AttemptResetsOnIdle) {
  Rig r;
  r.to_wait();
  r.advance(1'000);
  r.ev(ConnEvent::DeviceFound);
  r.ev(ConnEvent::ConnectFailed);
  ASSERT_EQ(r.m.attempt(), 2U);
  EXPECT_EQ(r.ev(ConnEvent::UserDisconnect), kActNone);
  EXPECT_EQ(r.m.state(), ConnState::Idle);
  EXPECT_EQ(r.m.attempt(), 0U);
  r.ev(ConnEvent::UserConnect);
  r.ev(ConnEvent::DeviceFound);
  r.ev(ConnEvent::ConnectFailed);
  EXPECT_EQ(r.m.retry_in_ms(r.now), 1'000U);
}

TEST(Connection, ScanTimeoutFirstAttemptGoesIdle) {
  Rig r;
  r.to_scanning();
  EXPECT_EQ(r.advance(9'999), kActNone);
  EXPECT_EQ(r.advance(1), kActStopScan);
  EXPECT_EQ(r.m.state(), ConnState::Idle);
  EXPECT_EQ(r.m.attempt(), 0U);
}

TEST(Connection, ScanTimeoutWhileReconnectingWaitsAgain) {
  Rig r;
  r.to_wait();
  r.advance(1'000);
  ASSERT_EQ(r.m.state(), ConnState::Scanning);
  ASSERT_EQ(r.m.attempt(), 1U);
  EXPECT_EQ(r.advance(10'000), kActStopScan);
  EXPECT_EQ(r.m.state(), ConnState::ReconnectWait);
  EXPECT_EQ(r.m.attempt(), 2U);
  EXPECT_EQ(r.m.retry_in_ms(r.now), 2'000U);
}

TEST(Connection, ConnectTimeout) {
  Rig r;
  r.to_connecting();
  EXPECT_EQ(r.advance(9'999), kActNone);
  EXPECT_EQ(r.advance(1), kActCancelConnection);
  EXPECT_EQ(r.m.state(), ConnState::ReconnectWait);
  EXPECT_EQ(r.m.attempt(), 1U);
}

TEST(Connection, DiscoveryTimeout) {
  Rig r;
  r.to_discovering();
  EXPECT_EQ(r.advance(9'999), kActNone);
  EXPECT_EQ(r.advance(1), kActCancelConnection);
  EXPECT_EQ(r.m.state(), ConnState::ReconnectWait);
  EXPECT_EQ(r.m.attempt(), 1U);
}

TEST(Connection, TimeoutsRestartOnEachEntry) {
  Rig r;
  r.to_scanning();
  r.advance(6'000);
  r.ev(ConnEvent::DeviceFound);
  EXPECT_EQ(r.advance(9'999), kActNone);  // connect timeout counts from DeviceFound
  r.ev(ConnEvent::Connected);
  EXPECT_EQ(r.advance(9'999), kActNone);  // discovery timeout counts from Connected
  EXPECT_EQ(r.advance(1), kActCancelConnection);
}

TEST(Connection, ReadyHasNoTimeout) {
  Rig r;
  r.to_ready();
  EXPECT_EQ(r.advance(100'000'000), kActNone);
  EXPECT_EQ(r.m.state(), ConnState::Ready);
}

TEST(Connection, CustomConfig) {
  ConnConfig cfg;
  cfg.scan_timeout_ms = 100;
  cfg.connect_timeout_ms = 200;
  cfg.discovery_timeout_ms = 300;
  cfg.backoff_initial_ms = 10;
  cfg.backoff_max_ms = 25;
  Rig r(0, cfg);
  r.to_connecting();
  EXPECT_EQ(r.advance(200), kActCancelConnection);
  EXPECT_EQ(r.m.retry_in_ms(r.now), 10U);
  r.advance(10);
  r.ev(ConnEvent::DeviceFound);
  r.ev(ConnEvent::ConnectFailed);
  EXPECT_EQ(r.m.retry_in_ms(r.now), 20U);
  r.advance(20);
  r.ev(ConnEvent::DeviceFound);
  r.ev(ConnEvent::ConnectFailed);
  EXPECT_EQ(r.m.retry_in_ms(r.now), 25U);  // capped
}

TEST(Connection, UserDisconnectFromEachState) {
  struct Case {
    ConnState from;
    std::uint8_t actions;
  };
  const std::array<Case, 5> cases = {{{ConnState::Scanning, kActStopScan},
                                      {ConnState::Connecting, kActCancelConnection},
                                      {ConnState::Discovering, kActCancelConnection},
                                      {ConnState::Ready, kActCancelConnection | kActLinkDown},
                                      {ConnState::ReconnectWait, kActNone}}};
  for (const Case& c : cases) {
    Rig r;
    r.to(c.from);
    EXPECT_EQ(r.ev(ConnEvent::UserDisconnect), c.actions) << static_cast<int>(c.from);
    EXPECT_EQ(r.m.state(), ConnState::Idle);
    EXPECT_EQ(r.m.attempt(), 0U);
    EXPECT_EQ(r.m.rejected_events(), 0U);
    EXPECT_EQ(r.advance(100'000), kActNone);  // no stale timer fires in IDLE
  }
}

TEST(Connection, BluetoothOffFromEachState) {
  struct Case {
    ConnState from;
    std::uint8_t actions;
  };
  const std::array<Case, 5> cases = {{{ConnState::Scanning, kActNone},
                                      {ConnState::Connecting, kActNone},
                                      {ConnState::Discovering, kActNone},
                                      {ConnState::Ready, kActLinkDown},
                                      {ConnState::ReconnectWait, kActNone}}};
  for (const Case& c : cases) {
    Rig r;
    r.to(c.from);
    EXPECT_EQ(r.ev(ConnEvent::BluetoothOff), c.actions) << static_cast<int>(c.from);
    EXPECT_EQ(r.m.state(), ConnState::Idle);
    EXPECT_EQ(r.m.attempt(), 0U);
    EXPECT_EQ(r.m.rejected_events(), 0U);
  }
}

// Allowed events per state; everything else must be rejected.
bool allowed(ConnState s, ConnEvent e) {
  if (s != ConnState::Idle && (e == ConnEvent::UserDisconnect || e == ConnEvent::BluetoothOff)) return true;
  switch (s) {
    case ConnState::Idle:
      return e == ConnEvent::UserConnect;
    case ConnState::Scanning:
      return e == ConnEvent::DeviceFound;
    case ConnState::Connecting:
      return e == ConnEvent::Connected || e == ConnEvent::ConnectFailed || e == ConnEvent::LinkLost;
    case ConnState::Discovering:
      return e == ConnEvent::DiscoveryDone || e == ConnEvent::DiscoveryFailed || e == ConnEvent::LinkLost;
    case ConnState::Ready:
      return e == ConnEvent::LinkLost;
    case ConnState::ReconnectWait:
      return false;
  }
  return false;
}

TEST(Connection, EveryRejectedEventIsCountedAndChangesNothing) {
  for (ConnState s : kAllStates) {
    for (ConnEvent e : kAllEvents) {
      if (allowed(s, e)) continue;
      Rig r(5'000);
      r.to(s);
      const std::uint32_t attempt = r.m.attempt();
      const std::uint32_t retry = r.m.retry_in_ms(r.now);
      const std::uint32_t before = r.m.rejected_events();
      EXPECT_EQ(r.ev(e), kActNone) << static_cast<int>(s) << "/" << static_cast<int>(e);
      EXPECT_EQ(r.m.state(), s);
      EXPECT_EQ(r.m.attempt(), attempt);
      EXPECT_EQ(r.m.retry_in_ms(r.now), retry);
      EXPECT_EQ(r.m.rejected_events(), before + 1U);
    }
  }
}

TEST(Connection, RejectedEventDoesNotRestartTimer) {
  Rig r;
  r.to_connecting();
  r.advance(9'000);
  r.ev(ConnEvent::UserConnect);  // rejected
  EXPECT_EQ(r.advance(1'000), kActCancelConnection);
}

TEST(Connection, PollDoesAtMostOneTransition) {
  Rig r;
  r.to_wait();
  // Far past the backoff and past the scan timeout of the next state: only one step per poll.
  EXPECT_EQ(r.advance(1'000'000), kActStartScan);
  EXPECT_EQ(r.m.state(), ConnState::Scanning);
  EXPECT_EQ(r.m.poll(r.now), kActNone);
  EXPECT_EQ(r.m.state(), ConnState::Scanning);
  r.now += 10'000;
  EXPECT_EQ(r.m.poll(r.now), kActStopScan);
  EXPECT_EQ(r.m.state(), ConnState::ReconnectWait);
  EXPECT_EQ(r.m.poll(r.now), kActNone);
}

TEST(Connection, WrapSafeTimes) {
  Rig r(0xFFFFFF00U);
  r.to_scanning();
  EXPECT_EQ(r.advance(9'999), kActNone);  // now has wrapped past 0
  EXPECT_LT(r.now, 0xFFFFFF00U);
  EXPECT_EQ(r.advance(1), kActStopScan);
  EXPECT_EQ(r.m.state(), ConnState::Idle);

  Rig w(0xFFFFFF00U);
  w.to_wait();
  EXPECT_EQ(w.m.retry_in_ms(w.now), 1'000U);
  EXPECT_EQ(w.advance(999), kActNone);
  EXPECT_EQ(w.m.retry_in_ms(w.now), 1U);
  EXPECT_EQ(w.advance(1), kActStartScan);
  EXPECT_EQ(w.advance(10'000), kActStopScan);
  EXPECT_EQ(w.m.state(), ConnState::ReconnectWait);
  EXPECT_EQ(w.m.retry_in_ms(w.now), 2'000U);

  Rig c(0xFFFFFF00U);
  c.to_connecting();
  EXPECT_EQ(c.advance(10'000), kActCancelConnection);
}

TEST(Connection, FullReconnectScenario) {
  Rig r;
  r.to_ready();
  r.advance(60'000);
  EXPECT_EQ(r.ev(ConnEvent::LinkLost), kActLinkDown);
  EXPECT_EQ(r.advance(1'000), kActStartScan);
  r.ev(ConnEvent::DeviceFound);
  r.ev(ConnEvent::Connected);
  EXPECT_EQ(r.ev(ConnEvent::DiscoveryDone), kActResetSession);
  EXPECT_EQ(r.m.state(), ConnState::Ready);
  EXPECT_EQ(r.m.attempt(), 0U);
  EXPECT_EQ(r.m.rejected_events(), 0U);
}

}  // namespace
