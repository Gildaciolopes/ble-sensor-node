# Feature Specification: MTU-Aware Log Transfer and Sensor State Machine

**Feature Branch**: `003-chunked-log-sensor`

**Created**: 2026-12-08

**Status**: Draft

**Input**: User description: "F3: Chunked transfer MTU-aware + sensor state machine (core/).
LOG_CHUNK with offset/total_len respecting the MTU; machine IDLE→MONITORING→ALARM→VENTING→COOLDOWN
with hysteresis, invalid transitions rejected and tested."

## Clarifications

### Session 2026-12-08

- Q: What is in the device log? → A: An event log of sensor state transitions in a fixed ring
  buffer (64 records). Each record is 8 bytes: `uptime_s:u32`, `from:u8`, `to:u8`, `ppm:u16`
  (little-endian). When full, the oldest record is overwritten. `CMD_GET_LOG` sends a snapshot,
  oldest first.
- Q: How is the chunk size chosen? → A: Data bytes per `LOG_CHUNK` =
  `min(ATT_MTU − 3 − 8 − 4, 502)`; an `ATT_MTU` below 23 is treated as 23 (8 data bytes). Over
  UART the maximum (502) is used.
- Q: What turns the fan on (`ALARM → VENTING`)? → A: Either `CMD_FAN on=1` while in `ALARM`, or
  automatically after `auto_vent_ms` (default 2 s) in `ALARM`.
- Q: What does the buzzer do? → A: On when entering `ALARM`; off on `CMD_SILENCE_ALARM` (only
  accepted in `ALARM`) and on entering `COOLDOWN` or `MONITORING`. The fan is on in `VENTING`
  and `COOLDOWN`, off otherwise.
- Q: How is a command rejected by the state machine reported? → A: The reliable layer still ACKs
  it (ACK means "delivered and valid", not "accepted"). The rejection is counted and visible in
  the next `TELEMETRY`/`STATUS`. Changing ACK semantics is out of scope for v0.1.
- Q: Which commands are valid where? → A: `CMD_SET_THRESHOLD` in every state if
  `threshold > hysteresis`; `CMD_FAN on=1` only in `ALARM`; `CMD_FAN on=0` never (the fan is
  controlled by the state machine for safety); `CMD_SILENCE_ALARM` only in `ALARM`; `CMD_GET_LOG`
  in every state, but refused while a log transfer is already running.

## User Scenarios & Testing *(mandatory)*

### User Story 1 - Sensor reacts to gas with hysteresis (Priority: P1)

The device warms up, monitors the gas level, raises an alarm at the threshold, vents, cools
down once the level falls below the threshold minus the hysteresis, and returns to monitoring.

**Why this priority**: it is the device's purpose; every other part reports or controls it.

**Independent Test**: drive the machine with a fake clock and a scripted ppm series; check
state, buzzer and fan after each step, and that every non-drawn transition is rejected.

**Acceptance Scenarios**:

1. **Given** power-on, **When** `warmup_ms` elapses, **Then** `IDLE → MONITORING`; readings during
   warm-up never raise an alarm.
2. **Given** `MONITORING` with threshold 300, **When** ppm reaches 300, **Then** `ALARM`, buzzer
   on, fan off.
3. **Given** `ALARM`, **When** `CMD_FAN on=1` arrives or `auto_vent_ms` elapses, **Then**
   `VENTING`, fan on.
4. **Given** `VENTING` with hysteresis 50, **When** ppm is 260, **Then** it stays in `VENTING`;
   **When** ppm is 249, **Then** `COOLDOWN`, buzzer off, fan still on.
5. **Given** `COOLDOWN`, **When** ppm rises to the threshold again, **Then** `ALARM`; **When**
   `cooldown_ms` elapses below it, **Then** `MONITORING`, fan off.
6. **Given** `ALARM`, **When** `CMD_SILENCE_ALARM` arrives, **Then** buzzer off, state stays
   `ALARM`, fan unchanged.
7. **Given** any state where a command's transition is not drawn (e.g. silence in `MONITORING`,
   fan on in `IDLE`, fan off in `VENTING`, threshold ≤ hysteresis), **When** it arrives, **Then**
   it is rejected, nothing changes and the rejection is counted.
8. **Given** each transition, **When** it happens, **Then** one record is appended to the event
   log.

---

### User Story 2 - Download the event log over any MTU (Priority: P1)

The app sends `CMD_GET_LOG`; the device streams its event log as reliable `LOG_CHUNK`s sized
for the negotiated MTU; the app reassembles it and knows when it is complete or failed.

**Why this priority**: moving data larger than one BLE packet is a core requirement of the
protocol (goal 3 in `docs/protocol.md`).

**Independent Test**: two endpoints over the fault-injection link with MTUs 23, 185 and 517;
compare the reassembled bytes with the device snapshot.

**Acceptance Scenarios**:

1. **Given** `ATT_MTU` 23, 185 or 517, **When** the log is sent, **Then** every `LOG_CHUNK` frame
   fits in `ATT_MTU − 3` bytes and carries `min(ATT_MTU − 15, 502)` data bytes (last one fewer).
2. **Given** a 512-byte log and a lossy link, **When** the app requests it, **Then** the app
   reassembles exactly the 512 bytes and reports completion once.
3. **Given** an empty log, **When** requested, **Then** one `LOG_CHUNK` with `total_len=0` is sent
   and the app reports an empty, complete log.
4. **Given** a transfer in progress, **When** a chunk fails after all retries or the link is
   reset, **Then** the device aborts the transfer and the app's partial result is discarded on
   the next request.
5. **Given** the app's buffer is smaller than `total_len`, **When** the first chunk arrives,
   **Then** the app reports "too large" and ignores the rest of that transfer.
6. **Given** a chunk whose `total_len` differs from the first chunk's or whose `offset` is not
   the next expected one, **When** it arrives, **Then** the app reports the transfer as failed.

---

### User Story 3 - Device node ties it together (Priority: P2)

One device object combines the endpoint, the sensor machine, the event log and the log sender,
so the macOS simulator and the ESP32 firmware share exactly the same behaviour.

**Independent Test**: app endpoint ↔ device node over the fault link: set threshold, raise ppm,
silence, send fan on, request the log; check telemetry states and the reassembled log.

**Acceptance Scenarios**:

1. **Given** a device node, **When** its periodic tick runs, **Then** it sends `TELEMETRY`
   (`ppm`, `state`, `uptime_s`) every `telemetry_ms` (default 1 s).
2. **Given** a command from the app, **When** it is delivered, **Then** it is applied to the
   sensor machine exactly once (even if the frame was duplicated on the link).
3. **Given** `CMD_GET_LOG`, **When** delivered, **Then** the log transfer starts with the current
   MTU; telemetry continues meanwhile.

### Edge Cases

- Log exactly a multiple of the chunk size (no short last chunk) and a log of one record.
- Ring buffer wrap: more than 64 transitions; the snapshot holds the latest 64, oldest first.
- MTU changes during a transfer: the running transfer keeps its chunk size; the next one uses the
  new MTU.
- `CMD_GET_LOG` while a transfer is running: refused (counted), current transfer continues.
- Readings exactly at `threshold − hysteresis` stay in `VENTING` (the condition is strict `<`).
- Clock wrap: all timers use the wrap-safe comparison.

## Requirements *(mandatory)*

### Functional Requirements

**Sensor state machine**

- **FR-001**: The machine MUST implement exactly the transitions in `docs/state-machines.md`
  (sensor) with the triggers in Clarifications, with configurable `threshold_ppm` (default 300),
  `hysteresis_ppm` (50), `warmup_ms` (10 s), `auto_vent_ms` (2 s), `cooldown_ms` (30 s).
- **FR-002**: Commands whose transition is not drawn MUST be rejected without side effects and
  counted.
- **FR-003**: The machine MUST expose state, buzzer and fan outputs, and use only the injected
  clock.
- **FR-004**: Every transition MUST append an 8-byte record to a 64-record ring event log.

**Log transfer**

- **FR-005**: A log sender MUST split a byte snapshot into reliable `LOG_CHUNK`s with
  `min(ATT_MTU − 15, 502)` data bytes, sending the next chunk only after the previous one is
  delivered, and MUST report completion or failure exactly once.
- **FR-006**: The snapshot MUST be taken when the transfer starts; later log changes do not
  affect a running transfer.
- **FR-007**: A log receiver MUST reassemble chunks into a caller-provided buffer, validate
  `total_len` consistency and in-order offsets, and report complete / too large / failed exactly
  once per transfer.
- **FR-008**: An empty log MUST be transferred as one `LOG_CHUNK` with `total_len=0`.

**Device node**

- **FR-009**: A device node MUST route `CMD_*` messages to the machine and `CMD_GET_LOG` to the
  log sender, send periodic `TELEMETRY`, answer with `STATUS` on request of its owner, accept MTU
  updates, and reset everything on disconnect.
- **FR-010**: All components MUST be allocation-free, exception-free and clock-injected.

**Tests and documentation**

- **FR-011**: Tests MUST cover every transition, every rejected command per state, every edge case
  above, and log transfers at MTU 23, 185 and 517 over a lossy fixed-seed link.
- **FR-012**: `docs/protocol.md` (log record format, chunk sizing, ACK semantics, command validity)
  and `docs/state-machines.md` (triggers, outputs, defaults) MUST be updated.

### Key Entities

- **Sensor machine**: state, buzzer, fan, threshold, hysteresis, timers, rejection counter.
- **Event log**: ring of 64 records `{uptime_s, from, to, ppm}`.
- **Log sender / receiver**: snapshot, chunk size, next offset; destination buffer, expected
  offset, total length, result.
- **Device node**: endpoint + machine + log + log sender + telemetry timer.

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001**: 100% of the drawn sensor transitions and 100% of the (state × command) rejections
  are exercised by tests.
- **SC-002**: A full 512-byte log is reassembled byte-for-byte at MTU 23, 185 and 517 over a link
  with 20% loss each way, with no frame exceeding `ATT_MTU − 3` bytes.
- **SC-003**: Results are identical on every run and on Clang and GCC.
- **SC-004**: The feature's tests run in under 5 seconds.

## Assumptions

- Only one log transfer at a time, device → app; app → device bulk transfer is not needed.
- ACK means delivered and valid; command acceptance is reported through telemetry/status (a
  dedicated result code may come later).
- Sensor readings come from the owner (simulated slider on macOS, ADC on the ESP32) through
  `update(ppm)`; calibration is out of scope.
