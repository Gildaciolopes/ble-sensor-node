#pragma once

#include <cstdint>

#include "bsn/clock.hpp"
#include "bsn/event_log.hpp"
#include "bsn/protocol.hpp"

namespace bsn {

struct SensorConfig {
  std::uint16_t threshold_ppm = 300;
  std::uint16_t hysteresis_ppm = 50;
  std::uint32_t warmup_ms = 10'000;
  std::uint32_t auto_vent_ms = 2'000;
  std::uint32_t cooldown_ms = 30'000;
};

/// `RejectedState`: not allowed in the current state; `RejectedValue`: a value never accepted.
enum class CommandResult : std::uint8_t { Accepted, RejectedState, RejectedValue };

/// Gas sensor state machine: IDLE -> MONITORING -> ALARM -> VENTING -> COOLDOWN.
///
/// Evaluation order: every `update()` / `tick()` first checks the timer-driven transition of the
/// current state; `update()` then checks the reading-driven transition only if no timer fired.
/// So one call causes at most one transition. Timer-driven: IDLE -> MONITORING (warm-up),
/// ALARM -> VENTING (auto-vent), COOLDOWN -> MONITORING (cooldown elapsed *and* the stored reading
/// is below the threshold). Reading-driven: MONITORING/COOLDOWN -> ALARM, VENTING -> COOLDOWN.
/// `set_threshold()` never evaluates transitions; the new value applies from the next `update()`.
class SensorMachine {
 public:
  /// Starts in IDLE at `clock.now_ms()`.
  SensorMachine(const Clock& clock, EventLog& log, SensorConfig cfg = {}) noexcept;

  /// Stores the reading, then evaluates the timer-driven and reading-driven transitions.
  void update(std::uint16_t ppm) noexcept;
  /// Evaluates the timer-driven transition only.
  void tick() noexcept;
  /// RejectedValue if `ppm <= hysteresis`.
  CommandResult set_threshold(std::uint16_t ppm) noexcept;
  /// `on=true` accepted only in ALARM (-> VENTING, else RejectedState); `on=false` is always
  /// RejectedValue (the state machine drives the fan).
  CommandResult fan(bool on) noexcept;
  /// Accepted only in ALARM (else RejectedState); buzzer off until the machine leaves ALARM/VENTING.
  CommandResult silence_alarm() noexcept;
  /// Back to IDLE (warm-up again), outputs off. Not a logged transition; threshold, last reading,
  /// rejection counter and the uptime epoch are kept.
  void restart() noexcept;

  SensorState state() const noexcept { return state_; }
  bool buzzer_on() const noexcept;
  bool fan_on() const noexcept;
  std::uint16_t ppm() const noexcept { return ppm_; }
  std::uint16_t threshold() const noexcept { return threshold_; }
  /// Whole seconds since construction.
  std::uint32_t uptime_s() const noexcept;
  std::uint32_t rejected_commands() const noexcept { return rejected_; }

 private:
  bool evaluate_timers() noexcept;
  bool evaluate_reading() noexcept;
  void transition(SensorState to) noexcept;
  CommandResult reject(CommandResult why) noexcept;

  const Clock& clock_;
  EventLog& log_;
  SensorConfig cfg_;
  std::uint16_t threshold_;
  std::uint16_t ppm_ = 0;
  SensorState state_ = SensorState::Idle;
  bool silenced_ = false;
  std::uint32_t epoch_ms_;
  std::uint32_t state_since_ms_;
  std::uint32_t rejected_ = 0;
};

}  // namespace bsn
