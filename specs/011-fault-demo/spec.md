# Feature Specification: Fault-injection demo

**Feature Branch**: `011-fault-demo`

**Created**: 2026-12-09

**Status**: Done

**Input**: Owner: "record the fault-injection video for the README".

## Clarifications

### Session 2026-12-09

- Q: What does the recording show? → A: The documented reference transfer (4,096 bytes, 32 chunks,
  30% drop each way, fixed seed, 42 retransmissions) packet by packet, in a terminal. It is
  simulated and says so; it makes no radio claim.
- Q: How is the recording kept honest and reproducible? → A: The trace comes from a tool built on
  the same core and the same fault link as the tests; its full output is a golden test in CI, and
  the GIF is re-recorded from a committed vhs tape.

## User Scenarios & Testing

### User Story 1 - See the reliability claim (Priority: P1)

A visitor opens the README and sees, without building anything, packets and ACKs being dropped,
chunks retransmitted, and the transfer ending with identical data.

**Acceptance Scenarios**:

1. **Given** the README, **When** it is opened on GitHub, **Then** an animated recording shows
   the trace and the final summary (42 retransmissions, data identical).
2. **Given** a clone, **When** `make demo` runs, **Then** the same trace is printed.

### User Story 2 - Trace guarded by CI (Priority: P1)

**Acceptance Scenarios**:

1. **Given** the default seed, **When** CI runs, **Then** the tool's output equals the committed
   golden trace and its summary matches `docs/protocol.md`.
2. **Given** 90% loss each way, **When** the tool runs, **Then** it reports FAILED and exits 1.
3. **Given** a bad argument, **When** the tool runs, **Then** it exits 2 with the usage text.

## Requirements

- **FR-001**: `tools/demo/bsn-faultdemo` (C++17, links `bsn_core`, reuses the header-only test
  fault link) with `--drop`, `--seed`, `--speed`, `--help`; one line per packet; summary with
  delivered chunks, exactly-once check, byte comparison, retransmissions, drops, duplicates,
  simulated time; exit 0/1/2.
- **FR-002**: Golden tests (`reference`, `no_loss`), help, bad argument, retry exhaustion; run by
  CTest on macOS and Linux.
- **FR-003**: `make demo`, `make demo-gif`, `docs/media/fault-demo.tape`, `docs/media/fault-demo.gif`
  in the README with a caption that says the run is simulated and seeded.

## Success Criteria

- **SC-001**: The README shows the recording; its summary numbers equal the documented ones.
- **SC-002**: CI fails if the trace changes without the golden file being updated.
