# Implementation Plan: Reliable Transfer and Fault Injection

**Branch**: `002-reliable-transfer` | **Date**: 2026-12-08 | **Spec**: [spec.md](spec.md)

## Summary

Add to `core/` an injected `Clock` and `Transport`, a stop-and-wait `ReliableSender`, a
`ReliableReceiver` with duplicate detection and NACKs, and an `Endpoint` that ties them to the
F1 parser over one byte stream. Add a host-only `FaultyLink` (test support) with seeded drop,
duplicate, reorder and corrupt faults and a simulated delay, then prove a 4 KB transfer survives
30% loss in both directions.

## Technical Context

**Language/Version**: C++17 (Clang, GCC 13) · **Dependencies**: none in `core/`; GoogleTest

**Testing**: GoogleTest, fake clock, simulated time (1 ms steps) · **Project Type**: library

**Constraints**: core components allocation-free, exception-free, no real time, no threads;
`FaultyLink` lives in `core/tests/support/` and may allocate (host only)

## Constitution Check

| Principle | Status |
|---|---|
| I. Honest README | Pass: retransmission count quoted from the asserted fixed-seed test; roadmap items ticked only with green CI |
| II. Portable core | Pass: time via `Clock`, bytes via `Transport`; no allocation in sender/receiver/endpoint (frame copy in a fixed array) |
| III. Spec and code together | Pass: `docs/protocol.md`, `docs/state-machines.md` updated in the same PR |
| IV. Deterministic tests | Pass: SplitMix64 seeds, fault probabilities in integer parts-per-million (no floating point), simulated clock |
| V. Thin adapters / VI. Secrets | N/A / Pass |

## Design decisions

- **D1 Clock**: `Clock::now_ms()` returns `uint32_t`; deadlines compared wrap-safe:
  `int32_t(now - deadline) >= 0`.
- **D2 Transport**: `Transport::write(bytes, len) -> bool`; one write = one frame = one packet. A
  refused write is treated like a lost packet (the timeout recovers).
- **D3 Outcome reporting**: `SenderListener::on_outcome(seq, Delivered|Failed)` called exactly once
  per reliable frame, from `on_frame` (ACK), `poll()` (timeout exhausted), `link_lost()` or
  `reset()`.
- **D4 Routing in `Endpoint`**: parser → `decode_message`; `ACK`/`NACK` → sender; reliable types
  (`CMD_*`, `LOG_CHUNK`) and unknown types → receiver (ACK/NACK + duplicate filter); `TELEMETRY`,
  `STATUS` → handler directly. Invalid unreliable frames and invalid ACK/NACK are dropped and
  counted.
- **D5 Unreliable `SEQ`**: `ACK`/`NACK` frames echo the answered `SEQ`; `TELEMETRY`/`STATUS` use a
  separate counter in `Endpoint`.
- **D6 Faults**: per packet, in order: drop? → corrupt one random bit? → schedule at
  `now + delay`; reorder adds `1..3 × delay` extra; duplicate schedules a second copy with its
  own extra delay. Same-time packets keep insertion order.

## Project Structure

```text
core/include/bsn/{clock.hpp, transport.hpp, reliable.hpp, endpoint.hpp}
core/src/{reliable.cpp, endpoint.cpp}
core/tests/support/fault_link.hpp     # FaultyLink, FakeClock (host-only test support)
core/tests/{reliable_test.cpp, endpoint_test.cpp, fault_link_test.cpp, transfer_test.cpp}
```

## Complexity Tracking

None.
