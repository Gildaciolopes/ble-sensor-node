// DeviceNode: command routing, telemetry cadence, log transfer and disconnect handling
// (spec 003 US3, FR-009, FR-010).
#include "bsn/device.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "bsn/endpoint.hpp"
#include "bsn/event_log.hpp"
#include "bsn/log_transfer.hpp"
#include "bsn/messages.hpp"
#include "bsn/protocol.hpp"
#include "bsn/reliable.hpp"
#include "support/fault_link.hpp"

namespace {

using bsn::DeviceConfig;
using bsn::DeviceNode;
using bsn::EventLog;
using bsn::LogReceiver;
using bsn::SensorState;
using bsn_test::FakeClock;
using bsn_test::FaultConfig;
using bsn_test::FaultyLink;

DeviceConfig short_config() {
  DeviceConfig cfg;
  cfg.sensor.warmup_ms = 1'000;
  cfg.sensor.cooldown_ms = 3'000;
  cfg.sensor.auto_vent_ms = 60'000;  // the scenario drives the fan by command
  cfg.reliable.timeout_ms = 100;
  cfg.reliable.max_retries = 12;
  return cfg;
}

class CountingTransport final : public bsn::Transport {
 public:
  bool write(const std::uint8_t* /*data*/, std::size_t /*len*/) noexcept override {
    ++writes;
    return true;
  }
  std::uint32_t writes = 0;
};

std::vector<std::uint8_t> frame(const bsn::Message& msg, std::uint8_t seq) {
  std::array<std::uint8_t, bsn::kMaxFrameSize> buf{};
  const bsn::EncodeResult enc = bsn::encode_message(msg, seq, buf.data(), buf.size());
  EXPECT_EQ(enc.status, bsn::EncodeStatus::Ok);
  return std::vector<std::uint8_t>(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(enc.size));
}

void feed(DeviceNode& d, const bsn::Message& msg, std::uint8_t seq) {
  const std::vector<std::uint8_t> f = frame(msg, seq);
  d.on_bytes(f.data(), f.size());
}

// Runs the device for `ms` simulated milliseconds, polling every millisecond (the clock moves
// first, so the final poll happens at the new time).
void run_device(DeviceNode& d, FakeClock& clock, std::uint32_t ms) {
  for (std::uint32_t i = 0; i < ms; ++i) {
    clock.advance(1);
    d.poll();
  }
}

// ---------------------------------------------------------------- telemetry

TEST(DeviceTelemetry, OneFramePerSecondOverFiveSeconds) {
  FakeClock clock;
  CountingTransport tx;
  DeviceNode d(tx, clock, short_config());
  run_device(d, clock, 999);
  EXPECT_EQ(tx.writes, 0U);  // first telemetry at telemetry_ms, not before
  run_device(d, clock, 1);
  EXPECT_EQ(tx.writes, 1U);
  run_device(d, clock, 4'000);
  EXPECT_EQ(tx.writes, 5U);
}

TEST(DeviceTelemetry, CadenceSurvivesClockWrap) {
  FakeClock clock;
  clock.set(0xFFFFFF00U);
  CountingTransport tx;
  DeviceNode d(tx, clock, short_config());
  run_device(d, clock, 5'000);
  EXPECT_EQ(tx.writes, 5U);
}

TEST(DeviceTelemetry, CarriesMachineValues) {
  FakeClock clock;
  FaultyLink link(1, clock, FaultConfig{}, FaultConfig{});
  DeviceNode d(link.side_a(), clock, short_config());
  d.set_reading(123);
  run_device(d, clock, 1'000);

  bsn::Message last{};
  bool got = false;
  struct H final : bsn::MessageHandler {
    H(bsn::Message& m, bool& g) : msg(m), got(g) {}
    bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& m) override {
      msg = m;
      got = true;
      return bsn::AckResult::Ok;
    }
    bsn::Message& msg;
    bool& got;
  } handler(last, got);
  struct L final : bsn::SenderListener {
    void on_outcome(std::uint8_t /*seq*/, bsn::TransferOutcome /*o*/) override {}
  } listener;
  bsn::Endpoint app(link.side_b(), clock, handler, listener);
  clock.advance(20);
  link.deliver({}, [&](const std::uint8_t* p, std::size_t n) { app.on_bytes(p, n); });
  ASSERT_TRUE(got);
  EXPECT_EQ(last.type, bsn::MsgType::Telemetry);
  EXPECT_EQ(last.telemetry.ppm, 123U);
  EXPECT_EQ(last.telemetry.state, SensorState::Monitoring);  // warm-up (1 s) elapsed
  EXPECT_EQ(last.telemetry.uptime_s, 1U);
}

// ---------------------------------------------------------------- commands

TEST(DeviceCommands, DuplicatedFrameAppliedOnce) {
  FakeClock clock;
  CountingTransport tx;
  DeviceNode d(tx, clock, short_config());
  run_device(d, clock, 1'000);
  d.set_reading(500);
  ASSERT_EQ(d.sensor().state(), SensorState::Alarm);

  feed(d, bsn::make_fan(true), 0);
  feed(d, bsn::make_fan(true), 0);  // same SEQ: duplicate, must not reach the machine
  EXPECT_EQ(d.sensor().state(), SensorState::Venting);
  EXPECT_EQ(d.sensor().rejected_commands(), 0U);
  EXPECT_EQ(d.endpoint().receiver_stats().applied, 1U);
  EXPECT_EQ(d.endpoint().receiver_stats().duplicates, 1U);
}

TEST(DeviceCommands, RejectedCommandChangesNothingAndIsCounted) {
  FakeClock clock;
  CountingTransport tx;
  DeviceNode d(tx, clock, short_config());
  run_device(d, clock, 1'000);
  ASSERT_EQ(d.sensor().state(), SensorState::Monitoring);

  feed(d, bsn::make_fan(false), 0);
  EXPECT_EQ(d.sensor().state(), SensorState::Monitoring);
  EXPECT_FALSE(d.sensor().fan_on());
  EXPECT_EQ(d.sensor().rejected_commands(), 1U);

  feed(d, bsn::make_silence_alarm(), 1);  // not in ALARM
  EXPECT_EQ(d.sensor().rejected_commands(), 2U);

  feed(d, bsn::make_set_threshold(400), 2);
  EXPECT_EQ(d.sensor().threshold(), 400U);
  EXPECT_EQ(d.sensor().rejected_commands(), 2U);
}

TEST(DeviceCommands, SendStatusReportsVersionThresholdAndFan) {
  FakeClock clock;
  FaultyLink link(1, clock, FaultConfig{}, FaultConfig{});
  DeviceConfig cfg = short_config();
  cfg.fw_version = 0x0102;
  DeviceNode d(link.side_a(), clock, cfg);
  bsn::Message last{};
  struct H final : bsn::MessageHandler {
    explicit H(bsn::Message& m) : msg(m) {}
    bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& m) override {
      msg = m;
      return bsn::AckResult::Ok;
    }
    bsn::Message& msg;
  } handler(last);
  struct L final : bsn::SenderListener {
    void on_outcome(std::uint8_t /*seq*/, bsn::TransferOutcome /*o*/) override {}
  } listener;
  bsn::Endpoint app(link.side_b(), clock, handler, listener);
  d.send_status();
  clock.advance(20);
  link.deliver({}, [&](const std::uint8_t* p, std::size_t n) { app.on_bytes(p, n); });
  ASSERT_EQ(last.type, bsn::MsgType::Status);
  EXPECT_EQ(last.status.fw_version, 0x0102U);
  EXPECT_EQ(last.status.threshold_ppm, 300U);
  EXPECT_FALSE(last.status.fan_on);
}

// ---------------------------------------------------------------- log transfer rules

TEST(DeviceLog, GetLogWhileActiveIsRefusedAndCounted) {
  FakeClock clock;
  CountingTransport tx;
  DeviceNode d(tx, clock, short_config());
  d.set_att_mtu(23);
  feed(d, bsn::make_get_log(), 0);
  ASSERT_TRUE(d.log_sender().active());
  EXPECT_EQ(d.rejected_get_log(), 0U);
  feed(d, bsn::make_get_log(), 1);
  EXPECT_EQ(d.rejected_get_log(), 1U);
  EXPECT_TRUE(d.log_sender().active());
}

TEST(DeviceLog, DisconnectMidTransferAbortsAndNewGetLogWorks) {
  FakeClock clock;
  CountingTransport tx;
  DeviceNode d(tx, clock, short_config());
  d.set_att_mtu(23);
  run_device(d, clock, 1'000);  // warm-up -> one logged transition
  d.set_reading(500);           // -> ALARM: second record
  ASSERT_EQ(d.log().size(), 2U);

  feed(d, bsn::make_get_log(), 0);
  run_device(d, clock, 1);  // first chunk goes out and is never acknowledged
  ASSERT_TRUE(d.log_sender().active());
  ASSERT_EQ(d.endpoint().sender().state(), bsn::SenderState::WaitAck);

  d.on_disconnect();
  EXPECT_FALSE(d.log_sender().active());
  EXPECT_EQ(d.endpoint().sender().state(), bsn::SenderState::Idle);
  EXPECT_EQ(d.log_sender().transfers_failed(), 0U);  // aborted, not failed

  feed(d, bsn::make_get_log(), 0);  // SEQ restarted by the new connection
  EXPECT_TRUE(d.log_sender().active());
  EXPECT_EQ(d.rejected_get_log(), 0U);
}

// ---------------------------------------------------------------- full scenario

struct AppSide final : bsn::MessageHandler {
  explicit AppSide(LogReceiver& r) : receiver(r) {}
  bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& msg) override {
    if (msg.type == bsn::MsgType::LogChunk) {
      static_cast<void>(receiver.on_chunk(msg.log_chunk));
    } else if (msg.type == bsn::MsgType::Telemetry) {
      telemetry = msg.telemetry;
      ++telemetry_count;
    }
    return bsn::AckResult::Ok;
  }
  LogReceiver& receiver;
  bsn::Telemetry telemetry{0, SensorState::Idle, 0};
  std::uint32_t telemetry_count = 0;
};

struct NoOutcome final : bsn::SenderListener {
  void on_outcome(std::uint8_t /*seq*/, bsn::TransferOutcome /*o*/) override {}
};

TEST(DeviceScenario, FullCycleOverLossyLink) {
  FakeClock clock;
  FaultConfig lossy;
  lossy.drop_ppm = 100'000;  // 10% each way
  lossy.delay_ms = 10;
  FaultyLink link(0xB5E4D1CEULL, clock, lossy, lossy);
  const DeviceConfig cfg = short_config();
  DeviceNode device(link.side_a(), clock, cfg);

  std::array<std::uint8_t, EventLog::kMaxBytes> buffer{};
  LogReceiver receiver(buffer.data(), buffer.size());
  AppSide app_side(receiver);
  NoOutcome app_listener;
  bsn::Endpoint app(link.side_b(), clock, app_side, app_listener, cfg.reliable);

  auto step = [&]() {
    clock.advance(1);
    link.deliver([&](const std::uint8_t* p, std::size_t n) { device.on_bytes(p, n); },
                 [&](const std::uint8_t* p, std::size_t n) { app.on_bytes(p, n); });
    device.poll();
    app.poll();
  };
  auto run_for = [&](std::uint32_t ms) {
    for (std::uint32_t i = 0; i < ms; ++i) step();
  };
  // Runs until `pred` holds; fails the test (and stops) after `limit_ms`.
  auto run_until = [&](std::uint32_t limit_ms, auto pred) {
    for (std::uint32_t i = 0; i < limit_ms; ++i) {
      if (pred()) return true;
      step();
    }
    return pred();
  };
  auto send_cmd = [&](const bsn::Message& msg) {
    ASSERT_TRUE(run_until(10'000, [&] { return app.sender().state() == bsn::SenderState::Idle; }));
    ASSERT_EQ(app.send_reliable(msg), bsn::SendResult::Ok);
    ASSERT_TRUE(run_until(10'000, [&] { return app.sender().state() == bsn::SenderState::Idle; }));
  };

  // Warm-up -> MONITORING.
  run_for(1'200);
  ASSERT_EQ(device.sensor().state(), SensorState::Monitoring);
  ASSERT_TRUE(run_until(10'000, [&] { return app_side.telemetry.state == SensorState::Monitoring; }));

  send_cmd(bsn::make_set_threshold(400));
  EXPECT_EQ(device.sensor().threshold(), 400U);

  // Rising reading -> ALARM, seen by the app in telemetry.
  device.set_reading(450);
  ASSERT_EQ(device.sensor().state(), SensorState::Alarm);
  ASSERT_TRUE(run_until(10'000, [&] { return app_side.telemetry.state == SensorState::Alarm; }));
  EXPECT_EQ(app_side.telemetry.ppm, 450U);
  EXPECT_TRUE(device.sensor().buzzer_on());

  send_cmd(bsn::make_silence_alarm());
  EXPECT_FALSE(device.sensor().buzzer_on());

  send_cmd(bsn::make_fan(true));
  EXPECT_EQ(device.sensor().state(), SensorState::Venting);
  EXPECT_TRUE(device.sensor().fan_on());

  // Rejected command: no change, counted.
  send_cmd(bsn::make_fan(false));
  EXPECT_EQ(device.sensor().state(), SensorState::Venting);
  EXPECT_EQ(device.sensor().rejected_commands(), 1U);

  // Falling reading -> COOLDOWN, then the cooldown elapses -> MONITORING.
  device.set_reading(100);
  ASSERT_EQ(device.sensor().state(), SensorState::Cooldown);
  ASSERT_TRUE(run_until(10'000, [&] { return app_side.telemetry.state == SensorState::Cooldown; }));
  run_for(cfg.sensor.cooldown_ms);
  ASSERT_EQ(device.sensor().state(), SensorState::Monitoring);

  // Log transfer at the smallest MTU.
  device.set_att_mtu(23);
  receiver.begin();
  send_cmd(bsn::make_get_log());
  ASSERT_TRUE(run_until(60'000, [&] { return receiver.result() == LogReceiver::Result::Complete; }));
  std::array<std::uint8_t, EventLog::kMaxBytes> expected{};
  const std::size_t n = device.log().serialize(expected.data(), expected.size());
  ASSERT_EQ(n, 5U * EventLog::kRecordSize);  // idle>mon, mon>alarm, alarm>venting, >cooldown, >mon
  ASSERT_EQ(receiver.size(), n);
  EXPECT_TRUE(
      std::equal(expected.begin(), expected.begin() + static_cast<std::ptrdiff_t>(n), buffer.begin()));

  ASSERT_TRUE(run_until(10'000, [&] { return !device.log_sender().active(); }));
  EXPECT_EQ(device.log_sender().transfers_completed(), 1U);
  EXPECT_EQ(device.log_sender().transfers_failed(), 0U);
  EXPECT_EQ(device.rejected_get_log(), 0U);
}

// ---------------------------------------------------------------- ACK result (F8)

/// Records the result of every ACK the device writes.
class AckRecorder final : public bsn::Transport {
 public:
  bool write(const std::uint8_t* data, std::size_t len) noexcept override {
    bsn::FrameView v{};
    bsn::Message m{};
    if (bsn::decode_frame(data, len, v) == bsn::DecodeStatus::Ok &&
        bsn::decode_message(v, m) == bsn::PayloadError::Ok && m.type == bsn::MsgType::Ack) {
      results.push_back(m.ack.result);
    }
    return true;
  }
  std::vector<bsn::AckResult> results;
};

TEST(DeviceAckResult, EachCommandReportsWhatTheMachineDid) {
  FakeClock clock;
  AckRecorder tx;
  DeviceNode d(tx, clock, short_config());
  run_device(d, clock, 1'000);
  ASSERT_EQ(d.sensor().state(), SensorState::Monitoring);

  feed(d, bsn::make_fan(true), 0);          // not in ALARM
  feed(d, bsn::make_silence_alarm(), 1);    // not in ALARM
  feed(d, bsn::make_fan(false), 2);         // never accepted
  feed(d, bsn::make_set_threshold(50), 3);  // == hysteresis
  feed(d, bsn::make_set_threshold(400), 4);
  d.set_reading(500);
  ASSERT_EQ(d.sensor().state(), SensorState::Alarm);
  feed(d, bsn::make_silence_alarm(), 5);
  feed(d, bsn::make_fan(true), 6);
  EXPECT_EQ(d.sensor().state(), SensorState::Venting);

  const std::vector<bsn::AckResult> want{bsn::AckResult::RejectedState,
                                         bsn::AckResult::RejectedState,
                                         bsn::AckResult::RejectedValue,
                                         bsn::AckResult::RejectedValue,
                                         bsn::AckResult::Ok,
                                         bsn::AckResult::Ok,
                                         bsn::AckResult::Ok};
  EXPECT_EQ(tx.results, want);
}

TEST(DeviceAckResult, GetLogWhileActiveIsBusy) {
  FakeClock clock;
  AckRecorder tx;
  DeviceNode d(tx, clock, short_config());
  d.set_att_mtu(23);
  feed(d, bsn::make_get_log(), 0);
  feed(d, bsn::make_get_log(), 1);
  const std::vector<bsn::AckResult> want{bsn::AckResult::Ok, bsn::AckResult::Busy};
  EXPECT_EQ(tx.results, want);
}

TEST(DeviceAckResult, DuplicateOfARejectedCommandRepeatsTheResultWithoutReapplying) {
  FakeClock clock;
  AckRecorder tx;
  DeviceNode d(tx, clock, short_config());
  run_device(d, clock, 1'000);
  feed(d, bsn::make_fan(true), 0);  // MONITORING: rejected
  d.set_reading(500);
  ASSERT_EQ(d.sensor().state(), SensorState::Alarm);
  feed(d, bsn::make_fan(true), 0);  // retransmission after a lost ACK: now ALARM, but a duplicate
  EXPECT_EQ(d.sensor().state(), SensorState::Alarm);  // not applied
  EXPECT_EQ(d.sensor().rejected_commands(), 1U);
  const std::vector<bsn::AckResult> want{bsn::AckResult::RejectedState, bsn::AckResult::RejectedState};
  EXPECT_EQ(tx.results, want);
}

struct ResultLog final : bsn::SenderListener {
  explicit ResultLog(const bsn::Endpoint*& ep) : endpoint(ep) {}
  void on_outcome(std::uint8_t /*seq*/, bsn::TransferOutcome o) override {
    delivered.push_back(o == bsn::TransferOutcome::Delivered);
    results.push_back(endpoint->sender().last_result());
  }
  const bsn::Endpoint*& endpoint;
  std::vector<bool> delivered;
  std::vector<bsn::AckResult> results;
};

struct IgnoreApp final : bsn::MessageHandler {
  bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& /*msg*/) override {
    return bsn::AckResult::Ok;
  }
};

TEST(DeviceAckResult, OutcomesMatchTheDeviceOverALossyLink) {
  FaultConfig lossy;
  lossy.drop_ppm = 300'000;  // 30% each way
  lossy.duplicate_ppm = 100'000;
  lossy.delay_ms = 10;
  for (std::uint64_t seed = 1; seed <= 5; ++seed) {
    SCOPED_TRACE(testing::Message() << "seed " << seed);
    FakeClock clock;
    FaultyLink link(seed, clock, lossy, lossy);
    DeviceNode device(link.side_a(), clock, short_config());
    const bsn::Endpoint* app_ptr = nullptr;
    ResultLog log(app_ptr);
    IgnoreApp handler;
    bsn::ReliableConfig cfg;
    cfg.timeout_ms = 100;
    cfg.max_retries = 12;
    bsn::Endpoint app(link.side_b(), clock, handler, log, cfg);
    app_ptr = &app;

    const auto step = [&](std::uint32_t ms) {
      for (std::uint32_t i = 0; i < ms; ++i) {
        clock.advance(1);
        link.deliver([&](const std::uint8_t* p, std::size_t n) { device.on_bytes(p, n); },
                     [&](const std::uint8_t* p, std::size_t n) { app.on_bytes(p, n); });
        device.poll();
        app.poll();
      }
    };
    const auto send = [&](const bsn::Message& m) {
      ASSERT_EQ(app.send_reliable(m), bsn::SendResult::Ok);
      while (app.sender().state() != bsn::SenderState::Idle) step(1);
    };
    step(1'000);  // warm-up: MONITORING
    send(bsn::make_fan(true));
    send(bsn::make_set_threshold(20));
    send(bsn::make_set_threshold(400));
    device.set_reading(500);
    send(bsn::make_fan(true));

    const std::vector<bool> all_delivered(4, true);
    const std::vector<bsn::AckResult> want{bsn::AckResult::RejectedState, bsn::AckResult::RejectedValue,
                                           bsn::AckResult::Ok, bsn::AckResult::Ok};
    EXPECT_EQ(log.delivered, all_delivered);
    EXPECT_EQ(log.results, want);
    EXPECT_EQ(device.sensor().state(), SensorState::Venting);
    EXPECT_EQ(device.sensor().rejected_commands(), 2U);  // each rejection counted once
  }
}

}  // namespace
