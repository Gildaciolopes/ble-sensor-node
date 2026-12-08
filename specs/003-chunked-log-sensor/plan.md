# Implementation Plan: MTU-Aware Log Transfer and Sensor State Machine

**Branch**: `003-chunked-log-sensor` | **Date**: 2026-12-08 | **Spec**: [spec.md](spec.md)

## Summary

Add the device's behaviour to `core/`: a sensor state machine with hysteresis and timers, a
64-record event log, an MTU-aware log sender and receiver built on the F2 reliable endpoint, and
a `DeviceNode` that combines them so the macOS simulator (F5) and the ESP32 firmware (F7) share
one implementation through the C API (F4).

## Technical Context

C++17, no dependencies in `core/`, GoogleTest; fake clock and the F2 `FaultyLink` for end-to-end
tests. Constraints as in F1/F2: no heap, no exceptions, no real time.

## Constitution Check

| Principle | Status |
|---|---|
| I. Honest README | Pass: two roadmap items ticked only after green CI |
| II. Portable core | Pass: fixed arrays (log 512 B, snapshot 512 B), injected clock |
| III. Spec and code together | Pass: protocol + state-machine docs in the same PR |
| IV. Deterministic tests | Pass: fake clock, fixed seeds; full transition and rejection tables |
| V. Thin adapters | Pass: `DeviceNode` puts all device logic in the core, leaving adapters as wiring |
| VI. No secrets | Pass |

## Design decisions

- **D1 Pull-style log sender**: `LogSender` does not hold an `Endpoint`; `DeviceNode` pumps it
  (`has_chunk_to_send` → `send_reliable(next_chunk())`) and forwards outcomes. Keeps it testable
  alone and avoids a second listener.
- **D2 Snapshot**: the sender copies the serialized log (≤ 512 B) at `start`, so transitions
  during a transfer cannot tear it.
- **D3 Command results**: `SensorMachine` returns `Accepted/Rejected`; `DeviceNode` counts
  rejections; the ACK is unchanged (spec Clarifications).
- **D4 Chunk size**: `min(att_mtu − 15, 502)` where 15 = 3 (ATT) + 8 (frame) + 4 (`total_len`,
  `offset`); MTU < 23 clamps to 23.

## Project Structure

```text
core/include/bsn/{event_log.hpp, sensor.hpp, log_transfer.hpp, device.hpp}
core/src/{event_log.cpp, sensor.cpp, log_transfer.cpp, device.cpp}
core/tests/{event_log_test.cpp, sensor_test.cpp, log_transfer_test.cpp, device_test.cpp}
```

## Complexity Tracking

None.
