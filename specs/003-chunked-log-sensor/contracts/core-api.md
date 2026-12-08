# Contract: F3 API (namespace `bsn`)

All core code: C++17, `noexcept`, no heap, no exceptions, injected `Clock`. Signatures may gain
`const`/`noexcept`; anything else that changes must be noted in the PR.

## `bsn/event_log.hpp`

```cpp
struct LogRecord { std::uint32_t uptime_s; SensorState from; SensorState to; std::uint16_t ppm; };

class EventLog {
 public:
  static constexpr std::size_t kCapacity = 64;
  static constexpr std::size_t kRecordSize = 8;   // uptime_s:u32, from:u8, to:u8, ppm:u16 (LE)
  static constexpr std::size_t kMaxBytes = kCapacity * kRecordSize;  // 512
  void append(const LogRecord& r) noexcept;       // overwrites the oldest when full
  std::size_t size() const noexcept;              // records held (<= 64)
  LogRecord at(std::size_t i) const noexcept;     // 0 = oldest
  std::size_t serialize(std::uint8_t* out, std::size_t cap) const noexcept;  // oldest first; returns bytes, 0 if cap too small (and size>0)
  void clear() noexcept;
};
```

## `bsn/sensor.hpp`

```cpp
struct SensorConfig {
  std::uint16_t threshold_ppm = 300;
  std::uint16_t hysteresis_ppm = 50;
  std::uint32_t warmup_ms = 10'000;
  std::uint32_t auto_vent_ms = 2'000;
  std::uint32_t cooldown_ms = 30'000;
};
enum class CommandResult : std::uint8_t { Accepted, Rejected };

class SensorMachine {
 public:
  SensorMachine(const Clock& clock, EventLog& log, SensorConfig cfg = {}) noexcept;  // starts IDLE at clock.now_ms()
  void update(std::uint16_t ppm) noexcept;   // new reading, then evaluate transitions and timers
  void tick() noexcept;                      // timers only (warm-up, auto-vent, cooldown)
  CommandResult set_threshold(std::uint16_t ppm) noexcept;  // rejected if ppm <= hysteresis
  CommandResult fan(bool on) noexcept;       // on=1 accepted only in ALARM (→ VENTING); on=0 always rejected
  CommandResult silence_alarm() noexcept;    // accepted only in ALARM (buzzer off)
  void restart() noexcept;                   // back to IDLE (warm-up again); not a logged transition
  SensorState state() const noexcept;
  bool buzzer_on() const noexcept;
  bool fan_on() const noexcept;
  std::uint16_t ppm() const noexcept;
  std::uint16_t threshold() const noexcept;
  std::uint32_t uptime_s() const noexcept;   // since construction
  std::uint32_t rejected_commands() const noexcept;
};
```

Transitions: `IDLE→MONITORING` (warm-up elapsed); `MONITORING→ALARM` (`ppm >= threshold`);
`ALARM→VENTING` (fan on command or `auto_vent_ms` in ALARM); `VENTING→COOLDOWN`
(`ppm < threshold − hysteresis`); `COOLDOWN→MONITORING` (`cooldown_ms` elapsed in COOLDOWN);
`COOLDOWN→ALARM` (`ppm >= threshold`). Outputs: buzzer on in ALARM and VENTING unless silenced,
off from COOLDOWN on; fan on in VENTING and COOLDOWN only. Silence lasts until the machine leaves
ALARM/VENTING. Each transition appends `{uptime_s, from, to, ppm}` to the log. Readings during
IDLE are stored but never trigger ALARM.

## `bsn/log_transfer.hpp`

```cpp
// Data bytes per LOG_CHUNK for a BLE ATT_MTU: min(att_mtu - 15, 502); att_mtu < 23 → 23.
std::size_t log_chunk_data_size(std::uint16_t att_mtu) noexcept;
inline constexpr std::uint16_t kUartAttMtu = 517;  // use the maximum over UART

class LogSender {
 public:
  bool start(const EventLog& log, std::uint16_t att_mtu) noexcept;  // snapshot; false if active
  bool active() const noexcept;
  bool has_chunk_to_send() const noexcept;   // active and not waiting for an outcome
  Message next_chunk() noexcept;             // precondition has_chunk_to_send(); marks waiting
  enum class Event : std::uint8_t { None, Completed, Failed };
  Event on_outcome(TransferOutcome o) noexcept;  // call for the outcome of the last chunk sent
  void abort() noexcept;                     // e.g. disconnect; no event
  std::uint32_t transfers_completed() const noexcept;
  std::uint32_t transfers_failed() const noexcept;
};

class LogReceiver {
 public:
  LogReceiver(std::uint8_t* buffer, std::size_t capacity) noexcept;
  enum class Result : std::uint8_t { Idle, InProgress, Complete, TooLarge, Failed };
  void begin() noexcept;                     // call when sending CMD_GET_LOG; result → InProgress
  // Returns the new result when this chunk changes it to a terminal one, otherwise InProgress
  // (or the current terminal result; chunks after a terminal result are ignored).
  Result on_chunk(const LogChunk& c) noexcept;
  Result result() const noexcept;
  std::size_t size() const noexcept;         // bytes received so far / total when complete
};
```

## `bsn/device.hpp`

```cpp
struct DeviceConfig {
  SensorConfig sensor{};
  ReliableConfig reliable{};
  std::uint32_t telemetry_ms = 1'000;
  std::uint16_t fw_version = 0x0001;
};

class DeviceNode final : private MessageHandler, private SenderListener {
 public:
  DeviceNode(Transport& t, const Clock& c, DeviceConfig cfg = {}) noexcept;
  void on_bytes(const std::uint8_t* data, std::size_t len) noexcept;
  void set_reading(std::uint16_t ppm) noexcept;   // forwards to SensorMachine::update
  void poll() noexcept;                           // sensor tick, endpoint poll, telemetry, log pump
  void set_att_mtu(std::uint16_t att_mtu) noexcept;
  void send_status() noexcept;                    // STATUS (fw_version, threshold, fan_on)
  void on_disconnect() noexcept;                  // endpoint.reset(), log sender abort
  const SensorMachine& sensor() const noexcept;
  const EventLog& log() const noexcept;
  const Endpoint& endpoint() const noexcept;
  const LogSender& log_sender() const noexcept;
  std::uint32_t rejected_get_log() const noexcept;
};
```

Routing: `CMD_SET_THRESHOLD`/`CMD_FAN`/`CMD_SILENCE_ALARM` → machine; `CMD_GET_LOG` →
`log_sender.start(log, mtu)` (refused and counted if active). Outcomes of `LOG_CHUNK` frames go to
the log sender. Telemetry is sent every `telemetry_ms` (first at `telemetry_ms`) with the
machine's `ppm`, `state`, `uptime_s`.
