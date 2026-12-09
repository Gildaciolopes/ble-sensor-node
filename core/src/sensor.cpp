#include "bsn/sensor.hpp"

namespace bsn {

SensorMachine::SensorMachine(const Clock& clock, EventLog& log, SensorConfig cfg) noexcept
    : clock_(clock),
      log_(log),
      cfg_(cfg),
      threshold_(cfg.threshold_ppm),
      epoch_ms_(clock.now_ms()),
      state_since_ms_(clock.now_ms()) {}

bool SensorMachine::buzzer_on() const noexcept {
  return (state_ == SensorState::Alarm || state_ == SensorState::Venting) && !silenced_;
}

bool SensorMachine::fan_on() const noexcept {
  return state_ == SensorState::Venting || state_ == SensorState::Cooldown;
}

std::uint32_t SensorMachine::uptime_s() const noexcept { return (clock_.now_ms() - epoch_ms_) / 1000U; }

void SensorMachine::transition(SensorState to) noexcept {
  log_.append(LogRecord{uptime_s(), state_, to, ppm_});
  if (to == SensorState::Alarm) {
    silenced_ = false;  // a new alarm sounds again
  }
  state_ = to;
  state_since_ms_ = clock_.now_ms();
}

bool SensorMachine::evaluate_timers() noexcept {
  const std::uint32_t now = clock_.now_ms();
  switch (state_) {
    case SensorState::Idle:
      if (time_reached(now, state_since_ms_ + cfg_.warmup_ms)) {
        transition(SensorState::Monitoring);
        return true;
      }
      break;
    case SensorState::Alarm:
      if (time_reached(now, state_since_ms_ + cfg_.auto_vent_ms)) {
        transition(SensorState::Venting);
        return true;
      }
      break;
    case SensorState::Cooldown:
      if (ppm_ < threshold_ && time_reached(now, state_since_ms_ + cfg_.cooldown_ms)) {
        transition(SensorState::Monitoring);
        return true;
      }
      break;
    case SensorState::Monitoring:
    case SensorState::Venting:
      break;
  }
  return false;
}

bool SensorMachine::evaluate_reading() noexcept {
  switch (state_) {
    case SensorState::Monitoring:
    case SensorState::Cooldown:
      if (ppm_ >= threshold_) {
        transition(SensorState::Alarm);
        return true;
      }
      break;
    case SensorState::Venting:
      if (static_cast<int>(ppm_) < static_cast<int>(threshold_) - static_cast<int>(cfg_.hysteresis_ppm)) {
        transition(SensorState::Cooldown);
        return true;
      }
      break;
    case SensorState::Idle:
    case SensorState::Alarm:
      break;
  }
  return false;
}

void SensorMachine::update(std::uint16_t ppm) noexcept {
  ppm_ = ppm;
  if (!evaluate_timers()) {
    evaluate_reading();
  }
}

void SensorMachine::tick() noexcept { evaluate_timers(); }

CommandResult SensorMachine::reject(CommandResult why) noexcept {
  ++rejected_;
  return why;
}

CommandResult SensorMachine::set_threshold(std::uint16_t ppm) noexcept {
  if (ppm <= cfg_.hysteresis_ppm) {
    return reject(CommandResult::RejectedValue);
  }
  threshold_ = ppm;
  return CommandResult::Accepted;
}

CommandResult SensorMachine::fan(bool on) noexcept {
  if (!on) {
    return reject(CommandResult::RejectedValue);
  }
  if (state_ != SensorState::Alarm) {
    return reject(CommandResult::RejectedState);
  }
  transition(SensorState::Venting);
  return CommandResult::Accepted;
}

CommandResult SensorMachine::silence_alarm() noexcept {
  if (state_ != SensorState::Alarm) {
    return reject(CommandResult::RejectedState);
  }
  silenced_ = true;
  return CommandResult::Accepted;
}

void SensorMachine::restart() noexcept {
  state_ = SensorState::Idle;
  silenced_ = false;
  state_since_ms_ = clock_.now_ms();
}

}  // namespace bsn
