#include "bsn/sensor.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>

namespace {

using bsn::CommandResult;
using bsn::EventLog;
using bsn::SensorConfig;
using bsn::SensorMachine;
using bsn::SensorState;

class TestClock final : public bsn::Clock {
 public:
  std::uint32_t now_ms() const noexcept override { return now; }
  std::uint32_t now = 0;
};

struct ClockHolder {
  explicit ClockHolder(std::uint32_t start) { clock.now = start; }
  TestClock clock;
};

// Defaults: threshold 300, hysteresis 50, warm-up 10 s, auto-vent 2 s, cooldown 30 s.
struct Fixture : ClockHolder {
  explicit Fixture(std::uint32_t start = 0, SensorConfig cfg = {})
      : ClockHolder(start), machine(clock, log, cfg) {}

  EventLog log;
  SensorMachine machine;

  SensorMachine& m() { return machine; }
  void advance(std::uint32_t ms) { clock.now += ms; }
  void to_monitoring() {
    advance(10'000);
    m().tick();
  }
  void to_alarm() {
    to_monitoring();
    m().update(300);
  }
  void to_venting() {
    to_alarm();
    m().fan(true);
  }
  void to_cooldown() {
    to_venting();
    m().update(249);
  }
  void go_to(SensorState s) {
    switch (s) {
      case SensorState::Idle:
        break;
      case SensorState::Monitoring:
        to_monitoring();
        break;
      case SensorState::Alarm:
        to_alarm();
        break;
      case SensorState::Venting:
        to_venting();
        break;
      case SensorState::Cooldown:
        to_cooldown();
        break;
    }
  }
};

TEST(Sensor, StartsIdleWithOutputsOff) {
  Fixture f;
  EXPECT_EQ(f.m().state(), SensorState::Idle);
  EXPECT_FALSE(f.m().buzzer_on());
  EXPECT_FALSE(f.m().fan_on());
  EXPECT_EQ(f.m().threshold(), 300U);
  EXPECT_EQ(f.m().rejected_commands(), 0U);
  EXPECT_EQ(f.log.size(), 0U);
}

TEST(Sensor, WarmupElapsesToMonitoring) {
  Fixture f;
  f.advance(9'999);
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Idle);
  f.advance(1);
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Monitoring);
  EXPECT_FALSE(f.m().buzzer_on());
  EXPECT_FALSE(f.m().fan_on());
}

TEST(Sensor, ReadingsDuringWarmupNeverAlarm) {
  Fixture f;
  f.m().update(1000);
  EXPECT_EQ(f.m().state(), SensorState::Idle);
  EXPECT_EQ(f.m().ppm(), 1000U);
  f.advance(9'999);
  f.m().update(1000);
  EXPECT_EQ(f.m().state(), SensorState::Idle);
}

TEST(Sensor, WarmupAndHighReadingTakeTwoUpdates) {
  Fixture f;
  f.advance(10'000);
  f.m().update(500);  // timer fires first: at most one transition per call
  EXPECT_EQ(f.m().state(), SensorState::Monitoring);
  EXPECT_EQ(f.log.size(), 1U);
  f.m().update(500);
  EXPECT_EQ(f.m().state(), SensorState::Alarm);
  EXPECT_EQ(f.log.size(), 2U);
}

TEST(Sensor, ReachingThresholdRaisesAlarm) {
  Fixture f;
  f.to_monitoring();
  f.m().update(299);
  EXPECT_EQ(f.m().state(), SensorState::Monitoring);
  f.m().update(300);
  EXPECT_EQ(f.m().state(), SensorState::Alarm);
  EXPECT_TRUE(f.m().buzzer_on());
  EXPECT_FALSE(f.m().fan_on());
}

TEST(Sensor, FanCommandVentsFromAlarm) {
  Fixture f;
  f.to_alarm();
  EXPECT_EQ(f.m().fan(true), CommandResult::Accepted);
  EXPECT_EQ(f.m().state(), SensorState::Venting);
  EXPECT_TRUE(f.m().fan_on());
  EXPECT_TRUE(f.m().buzzer_on());
}

TEST(Sensor, AutoVentTimerVentsFromAlarm) {
  Fixture f;
  f.to_alarm();
  f.advance(1'999);
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Alarm);
  f.advance(1);
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Venting);
  EXPECT_TRUE(f.m().fan_on());
}

TEST(Sensor, UpdateEvaluatesTimers) {
  Fixture f;
  f.to_alarm();
  f.advance(2'000);
  f.m().update(400);
  EXPECT_EQ(f.m().state(), SensorState::Venting);
}

TEST(Sensor, HysteresisBoundaryStaysVenting) {
  Fixture f;
  f.to_venting();
  f.m().update(260);
  EXPECT_EQ(f.m().state(), SensorState::Venting);
  f.m().update(250);  // exactly threshold - hysteresis: strict < keeps VENTING
  EXPECT_EQ(f.m().state(), SensorState::Venting);
  f.m().update(249);
  EXPECT_EQ(f.m().state(), SensorState::Cooldown);
  EXPECT_FALSE(f.m().buzzer_on());
  EXPECT_TRUE(f.m().fan_on());
}

TEST(Sensor, CooldownRealarmsAtThreshold) {
  Fixture f;
  f.to_cooldown();
  f.m().update(299);
  EXPECT_EQ(f.m().state(), SensorState::Cooldown);
  f.m().update(300);
  EXPECT_EQ(f.m().state(), SensorState::Alarm);
  EXPECT_TRUE(f.m().buzzer_on());
  EXPECT_FALSE(f.m().fan_on());
}

TEST(Sensor, CooldownElapsedReturnsToMonitoring) {
  Fixture f;
  f.to_cooldown();
  f.advance(29'999);
  f.m().update(100);
  EXPECT_EQ(f.m().state(), SensorState::Cooldown);
  f.advance(1);
  f.m().update(100);
  EXPECT_EQ(f.m().state(), SensorState::Monitoring);
  EXPECT_FALSE(f.m().fan_on());
  EXPECT_FALSE(f.m().buzzer_on());
}

TEST(Sensor, CooldownTimerOnlyFiresBelowThreshold) {
  Fixture f;
  f.to_cooldown();
  f.advance(30'000);
  f.m().update(300);  // elapsed but not below the threshold: re-alarm instead
  EXPECT_EQ(f.m().state(), SensorState::Alarm);
}

TEST(Sensor, SilenceTurnsBuzzerOffAndKeepsState) {
  Fixture f;
  f.to_alarm();
  EXPECT_EQ(f.m().silence_alarm(), CommandResult::Accepted);
  EXPECT_EQ(f.m().state(), SensorState::Alarm);
  EXPECT_FALSE(f.m().buzzer_on());
  EXPECT_FALSE(f.m().fan_on());
  EXPECT_EQ(f.m().silence_alarm(), CommandResult::Accepted);  // idempotent
  EXPECT_EQ(f.m().rejected_commands(), 0U);
}

TEST(Sensor, SilenceLastsThroughVentingButNotNextAlarm) {
  Fixture f;
  f.to_alarm();
  f.m().silence_alarm();
  f.advance(2'000);
  f.m().tick();  // auto-vent
  ASSERT_EQ(f.m().state(), SensorState::Venting);
  EXPECT_FALSE(f.m().buzzer_on());
  f.m().update(100);
  ASSERT_EQ(f.m().state(), SensorState::Cooldown);
  f.m().update(300);
  ASSERT_EQ(f.m().state(), SensorState::Alarm);
  EXPECT_TRUE(f.m().buzzer_on());
}

TEST(Sensor, ThresholdChangeAppliesFromNextUpdate) {
  Fixture f;
  f.to_monitoring();
  f.m().update(200);
  EXPECT_EQ(f.m().set_threshold(150), CommandResult::Accepted);
  EXPECT_EQ(f.m().threshold(), 150U);
  EXPECT_EQ(f.m().state(), SensorState::Monitoring);
  f.m().update(200);
  EXPECT_EQ(f.m().state(), SensorState::Alarm);
}

TEST(Sensor, ThresholdAboveHysteresisBoundary) {
  Fixture f;
  EXPECT_EQ(f.m().set_threshold(50), CommandResult::RejectedValue);
  EXPECT_EQ(f.m().threshold(), 300U);
  EXPECT_EQ(f.m().set_threshold(51), CommandResult::Accepted);
  EXPECT_EQ(f.m().threshold(), 51U);
}

TEST(Sensor, EveryTransitionIsLogged) {
  Fixture f;
  f.to_cooldown();
  f.advance(30'000);
  f.m().update(100);  // -> Monitoring
  ASSERT_EQ(f.log.size(), 5U);
  const SensorState expected[5][2] = {{SensorState::Idle, SensorState::Monitoring},
                                      {SensorState::Monitoring, SensorState::Alarm},
                                      {SensorState::Alarm, SensorState::Venting},
                                      {SensorState::Venting, SensorState::Cooldown},
                                      {SensorState::Cooldown, SensorState::Monitoring}};
  for (std::size_t i = 0; i < 5; ++i) {
    EXPECT_EQ(f.log.at(i).from, expected[i][0]) << i;
    EXPECT_EQ(f.log.at(i).to, expected[i][1]) << i;
  }
  EXPECT_EQ(f.log.at(0).uptime_s, 10U);
  EXPECT_EQ(f.log.at(1).ppm, 300U);
  EXPECT_EQ(f.log.at(3).ppm, 249U);
  EXPECT_EQ(f.log.at(4).uptime_s, 40U);
  EXPECT_EQ(f.log.at(4).ppm, 100U);
}

TEST(Sensor, UptimeCountsSecondsSinceConstruction) {
  Fixture f(5'000);
  EXPECT_EQ(f.m().uptime_s(), 0U);
  f.advance(2'999);
  EXPECT_EQ(f.m().uptime_s(), 2U);
  f.advance(1);
  EXPECT_EQ(f.m().uptime_s(), 3U);
}

TEST(Sensor, RestartReturnsToIdleAndWarmsUpAgain) {
  Fixture f;
  f.to_venting();
  ASSERT_EQ(f.m().set_threshold(400), CommandResult::Accepted);
  EXPECT_EQ(f.m().fan(false), CommandResult::RejectedValue);
  const std::size_t logged = f.log.size();
  f.advance(500);
  f.m().restart();
  EXPECT_EQ(f.m().state(), SensorState::Idle);
  EXPECT_FALSE(f.m().buzzer_on());
  EXPECT_FALSE(f.m().fan_on());
  EXPECT_EQ(f.log.size(), logged);  // not a logged transition
  EXPECT_EQ(f.m().threshold(), 400U);
  EXPECT_EQ(f.m().rejected_commands(), 1U);
  f.m().update(1000);
  EXPECT_EQ(f.m().state(), SensorState::Idle);
  f.advance(9'999);
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Idle);
  f.advance(1);
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Monitoring);
}

TEST(Sensor, RestartDropsSilenceSoNextAlarmSounds) {
  Fixture f;
  f.to_alarm();
  f.m().silence_alarm();
  f.m().restart();
  f.to_alarm();
  ASSERT_EQ(f.m().state(), SensorState::Alarm);
  EXPECT_TRUE(f.m().buzzer_on());
}

TEST(Sensor, TimersAreWrapSafeNearMaxClock) {
  Fixture f(0xFFFFFFF0U);
  f.advance(9'999);  // crosses 2^32
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Idle);
  f.advance(1);
  f.m().tick();
  ASSERT_EQ(f.m().state(), SensorState::Monitoring);
  EXPECT_EQ(f.m().uptime_s(), 10U);
  f.m().update(300);
  ASSERT_EQ(f.m().state(), SensorState::Alarm);
  f.advance(1'999);
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Alarm);
  f.advance(1);
  f.m().tick();
  ASSERT_EQ(f.m().state(), SensorState::Venting);
  f.m().update(100);
  ASSERT_EQ(f.m().state(), SensorState::Cooldown);
  f.advance(30'000);
  f.m().update(100);
  EXPECT_EQ(f.m().state(), SensorState::Monitoring);
  EXPECT_EQ(f.log.at(0).uptime_s, 10U);
}

TEST(Sensor, CustomConfigIsHonoured) {
  SensorConfig cfg;
  cfg.threshold_ppm = 100;
  cfg.hysteresis_ppm = 10;
  cfg.warmup_ms = 100;
  cfg.auto_vent_ms = 50;
  cfg.cooldown_ms = 70;
  Fixture f(0, cfg);
  f.advance(100);
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Monitoring);
  f.m().update(100);
  f.advance(50);
  f.m().tick();
  EXPECT_EQ(f.m().state(), SensorState::Venting);
  f.m().update(89);
  EXPECT_EQ(f.m().state(), SensorState::Cooldown);
  f.advance(70);
  f.m().update(89);
  EXPECT_EQ(f.m().state(), SensorState::Monitoring);
}

// ---- Rejection table: every (state x command) pair ----

enum class Cmd : std::uint8_t { ThresholdValid, ThresholdTooLow, FanOn, FanOff, Silence };

CommandResult apply(SensorMachine& m, Cmd c) {
  switch (c) {
    case Cmd::ThresholdValid:
      return m.set_threshold(400);
    case Cmd::ThresholdTooLow:
      return m.set_threshold(50);  // == hysteresis
    case Cmd::FanOn:
      return m.fan(true);
    case Cmd::FanOff:
      return m.fan(false);
    case Cmd::Silence:
      return m.silence_alarm();
  }
  return CommandResult::RejectedValue;
}

CommandResult expected_result(SensorState s, Cmd c) {
  switch (c) {
    case Cmd::ThresholdValid:
      return CommandResult::Accepted;
    case Cmd::FanOn:
    case Cmd::Silence:
      return s == SensorState::Alarm ? CommandResult::Accepted : CommandResult::RejectedState;
    case Cmd::ThresholdTooLow:
    case Cmd::FanOff:
      return CommandResult::RejectedValue;
  }
  return CommandResult::RejectedValue;
}

TEST(Sensor, CommandAcceptanceTableForEveryStateAndCommand) {
  const std::array<SensorState, 5> states{SensorState::Idle, SensorState::Monitoring, SensorState::Alarm,
                                          SensorState::Venting, SensorState::Cooldown};
  const std::array<Cmd, 5> cmds{Cmd::ThresholdValid, Cmd::ThresholdTooLow, Cmd::FanOn, Cmd::FanOff,
                                Cmd::Silence};
  for (const SensorState s : states) {
    for (const Cmd c : cmds) {
      SCOPED_TRACE(testing::Message() << "state=" << static_cast<int>(s) << " cmd=" << static_cast<int>(c));
      Fixture f;
      f.go_to(s);
      ASSERT_EQ(f.m().state(), s);
      const bool buzzer = f.m().buzzer_on();
      const bool fan = f.m().fan_on();
      const std::uint16_t threshold = f.m().threshold();
      const std::uint16_t ppm = f.m().ppm();
      const std::size_t logged = f.log.size();
      const std::uint32_t rejected = f.m().rejected_commands();

      const CommandResult r = apply(f.m(), c);

      const CommandResult want = expected_result(s, c);
      EXPECT_EQ(r, want);
      if (want == CommandResult::Accepted) {
        EXPECT_EQ(f.m().rejected_commands(), rejected);
      } else {
        EXPECT_EQ(f.m().rejected_commands(), rejected + 1U);
        EXPECT_EQ(f.m().state(), s);
        EXPECT_EQ(f.m().buzzer_on(), buzzer);
        EXPECT_EQ(f.m().fan_on(), fan);
        EXPECT_EQ(f.m().threshold(), threshold);
        EXPECT_EQ(f.m().ppm(), ppm);
        EXPECT_EQ(f.log.size(), logged);
      }
    }
  }
}

TEST(Sensor, RejectionCounterAccumulates) {
  Fixture f;
  f.m().fan(true);
  f.m().fan(false);
  f.m().silence_alarm();
  f.m().set_threshold(10);
  EXPECT_EQ(f.m().rejected_commands(), 4U);
}

}  // namespace
