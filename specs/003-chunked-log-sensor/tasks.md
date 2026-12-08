# Tasks: MTU-Aware Log Transfer and Sensor State Machine

**Input**: `specs/003-chunked-log-sensor/` (spec, plan, contracts/core-api.md)

**Gate**: `make build && make test && make lint`; before the PR `make test-linux`, `make firmware`.

## Phase 1: User Story 1 — sensor machine (P1)

- [x] T001 [P] [US1] `core/tests/event_log_test.cpp` then `core/include/bsn/event_log.hpp` +
  `core/src/event_log.cpp`: append, wrap after 64, oldest-first `at`/`serialize`, byte layout,
  cap too small, clear
- [x] T002 [P] [US1] `core/tests/sensor_test.cpp` then `core/include/bsn/sensor.hpp` +
  `core/src/sensor.cpp`: every drawn transition, outputs (buzzer/fan) per state, hysteresis
  boundary (`threshold − hysteresis` stays VENTING), warm-up ignores readings, auto-vent timer,
  cooldown timer and re-alarm, silence semantics, full (state × command) rejection table, log
  record per transition, `restart()`, wrap-safe timers near `0xFFFFFFFF`

## Phase 2: User Story 2 — log transfer (P1)

- [x] T003 [P] [US2] `core/tests/log_transfer_test.cpp` then `core/include/bsn/log_transfer.hpp` +
  `core/src/log_transfer.cpp`: `log_chunk_data_size` (MTU 20, 23, 185, 247, 517, 65535); sender
  chunking incl. exact multiple, one record, empty log; snapshot isolation; failure → Failed once;
  receiver complete / too large / total_len mismatch / out-of-order offset / chunks after
  terminal ignored; end-to-end over two `Endpoint`s + `FaultyLink` (20% drop each way) at MTU 23,
  185, 517 with a 512-byte log, asserting each frame written ≤ `ATT_MTU − 3` bytes
  (Depends on `event_log.hpp` from T001 for `start(const EventLog&)`: if T001 is not merged yet,
  build a local `EventLog` stub only in the worktree and do not commit it.)

## Phase 3: User Story 3 — device node (P2)

- [x] T004 [US3] `core/tests/device_test.cpp` then `core/include/bsn/device.hpp` +
  `core/src/device.cpp`: telemetry cadence; commands applied once despite duplicates; full
  scenario over `FaultyLink` (app endpoint ↔ device): threshold, rising ppm → ALARM in telemetry,
  silence, fan on → VENTING, falling ppm → COOLDOWN → MONITORING, `CMD_GET_LOG` → app reassembles
  a log equal to `device.log()` serialized; GET_LOG while active refused; disconnect aborts
- [x] T005 Docs: `docs/protocol.md` (log record format, chunk sizing table for MTU 23/185/517, ACK
  semantics, command validity per state) and `docs/state-machines.md` (triggers, outputs,
  defaults, rejection rule)
- [x] T006 README: tick "MTU-aware chunked transfer" and "Sensor state machine" after green CI

## Dependencies

{T001, T002, T003} in parallel (T003 needs T001's header: T001 is small and goes first) → T004 →
T005 → T006
