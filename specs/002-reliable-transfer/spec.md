# Feature Specification: Reliable Transfer and Fault Injection

**Feature Branch**: `002-reliable-transfer`

**Created**: 2026-12-08

**Status**: Draft

**Input**: User description: "F2: Reliable transfer + fault injection (core/). Stop-and-wait with
SEQ, ACK/NACK, timeout + retransmission with the same SEQ, N attempts → FAILED, duplicate
detection (ACK again, do not re-apply). Injected clock. In-memory link with fault injection
(drop / duplicate / reorder / corrupt, fixed seed). Key test: a 4 KB transfer arrives intact with
30% loss; report the number of retransmissions."

## Clarifications

### Session 2026-12-08

- Q: Which frames are reliable? → A: Commands (`CMD_*`) and `LOG_CHUNK` are sent reliably and
  must be acknowledged. `TELEMETRY`, `STATUS`, `ACK` and `NACK` are fire-and-forget.
- Q: What `SEQ` do unreliable frames carry? → A: `ACK`/`NACK` frames carry the `SEQ` they answer
  (also in the payload). `TELEMETRY`/`STATUS` use a separate rolling counter that never affects
  the reliable sequence.
- Q: How does the receiver tell a new frame from a duplicate? → A: It remembers the last accepted
  reliable `SEQ`. The next expected is `last + 1` (mod 256). A `SEQ` equal to `last` or up to 127
  behind is a duplicate: ACK again, do not re-apply. Any other `SEQ` (ahead) is accepted as new
  and resynchronizes the receiver. After a reset (new connection) the first reliable frame is
  accepted whatever its `SEQ`.
- Q: What does a NACK do at the sender? → A: It triggers an immediate retransmission of the same
  `SEQ`, counted as a retry like a timeout. An `ACK` or `NACK` for a `SEQ` that is not in flight
  is ignored.
- Q: Defaults? → A: Timeout 500 ms, 5 retries (6 attempts in total); both configurable.
- Q: Does a bad-CRC frame get a NACK? → A: No. The receiver cannot trust its `SEQ`, so it is
  dropped and the sender's timeout recovers it. NACK reasons `0x02..0x04` are sent for frames
  that pass the CRC but fail payload validation.

## User Scenarios & Testing *(mandatory)*

The users are the device and app endpoints built on the core, and the developer proving that
the protocol survives a bad link.

### User Story 1 - A command is delivered exactly once despite loss (Priority: P1)

The app sends a command (e.g. set threshold). The device applies it exactly once and the app
learns that it was delivered, or that delivery failed after N attempts.

**Why this priority**: commands that are lost silently or applied twice (e.g. toggling the fan)
make the product unsafe. This is the core reliability promise.

**Independent Test**: two endpoints connected by a scripted link: drop the first copy, drop the
first ACK, duplicate a frame; check the command is applied once and the sender reports success.

**Acceptance Scenarios**:

1. **Given** an idle sender, **When** it sends a command and the ACK arrives, **Then** the sender
   reports "delivered" and returns to idle with the next `SEQ` ready.
2. **Given** a sent command whose frame is lost, **When** the timeout elapses, **Then** the sender
   retransmits the same bytes with the same `SEQ`.
3. **Given** a command applied by the receiver whose ACK is lost, **When** the retransmission
   arrives, **Then** the receiver ACKs again and does not apply it a second time.
4. **Given** a command that is never acknowledged, **When** N retries have timed out, **Then**
   the sender reports "failed" and returns to idle.
5. **Given** a sender waiting for an ACK, **When** the link is reported lost, **Then** the sender
   reports "failed" immediately.
6. **Given** a frame with a valid CRC but an invalid payload, **When** it arrives, **Then** the
   receiver replies NACK with the matching reason and does not apply it; the sender retransmits.
7. **Given** a sender waiting for an ACK, **When** a new send is requested, **Then** it is refused
   as busy (one frame in flight).

---

### User Story 2 - Fault-injection link (Priority: P1)

A developer connects two endpoints with an in-memory link that drops, duplicates, reorders and
corrupts packets with configured probabilities and a fixed seed, and with a delivery delay, so
any failure can be reproduced exactly.

**Why this priority**: the project's claim ("survives a bad radio link") is only credible if it is
demonstrated with reproducible faults.

**Independent Test**: push known packets through the link with each fault enabled alone and
check counts and order; run twice with the same seed and compare.

**Acceptance Scenarios**:

1. **Given** drop probability 1.0, **When** packets are sent, **Then** none are delivered.
2. **Given** duplicate probability 1.0, **When** a packet is sent, **Then** it is delivered twice.
3. **Given** reorder enabled, **When** several packets are sent, **Then** some arrive out of
   order, and all arrive.
4. **Given** corrupt probability 1.0, **When** a packet is sent, **Then** it arrives with exactly
   one bit flipped.
5. **Given** the same seed and the same inputs, **When** the link runs twice, **Then** both runs
   deliver identical bytes at identical times and report identical counters.

---

### User Story 3 - Large transfer over a lossy link (Priority: P1)

The device sends 4 KB to the app as a sequence of reliable frames over a link losing 30% of
packets in both directions (plus duplicates, reordering and corruption in a second scenario).
All bytes arrive intact and in order; the number of retransmissions is reported.

**Why this priority**: it is the headline result shown in the README.

**Independent Test**: fixed-seed simulation with a fake clock; compare received bytes with the
sent bytes; read the retransmission counter.

**Acceptance Scenarios**:

1. **Given** a 4,096-byte buffer sent as consecutive `LOG_CHUNK` frames over a link with 30%
   drop in each direction, **When** the simulation runs, **Then** the receiver reassembles the
   exact 4,096 bytes and the sender reports the number of retransmissions.
2. **Given** the same transfer with drop, duplicate, reorder and corruption all enabled, **When**
   it runs, **Then** the bytes still arrive intact and no chunk is applied twice.

---

### Edge Cases

- `SEQ` wraps from 255 to 0 during a long transfer (more than 256 frames).
- An ACK for the previous `SEQ` arrives late (after the next frame was sent): ignored.
- A duplicate arrives after the receiver already accepted the next frame: ACKed, not applied.
- ACK and retransmission cross on the link (ACK arrives after a retransmit was sent): the sender
  completes; the receiver ACKs the late duplicate again; the extra ACK is ignored.
- A reliable frame arrives while the receiver's endpoint is also a sender waiting for its own
  ACK: both directions work independently.
- Timeout exactly at the deadline: retransmission happens when `now >= deadline`.
- Clock wrap of the 32-bit millisecond counter (~49.7 days): deadlines use wrap-safe comparison.

## Requirements *(mandatory)*

### Functional Requirements

**Sender (stop-and-wait)**

- **FR-001**: The sender MUST keep at most one reliable frame in flight; a send while waiting
  MUST be refused as busy without side effects.
- **FR-002**: Each new reliable frame MUST use the next `SEQ` (wrapping 255 → 0).
- **FR-003**: When no matching ACK arrives before the timeout, the sender MUST retransmit the
  identical frame (same `SEQ`, same bytes) and restart the timer.
- **FR-004**: A NACK for the in-flight `SEQ` MUST cause an immediate retransmission, counted as a
  retry.
- **FR-005**: After the configured number of retries (default 5) without an ACK, the sender MUST
  report failure for that `SEQ` and return to idle; a link-lost signal MUST do the same at once.
- **FR-006**: ACKs or NACKs for a `SEQ` that is not in flight MUST be ignored.
- **FR-007**: The sender MUST report each outcome (delivered / failed) exactly once to its owner,
  and keep counters: frames sent, retransmissions, timeouts, NACKs received, failures.

**Receiver**

- **FR-008**: The receiver MUST ACK every reliable frame that passes CRC and payload validation,
  and apply it to its owner exactly once (duplicate rule in Clarifications).
- **FR-009**: A reliable frame that fails payload validation MUST be answered with a NACK
  carrying the reason (`0x02`, `0x03`, `0x04`) and MUST NOT be applied or update the last `SEQ`.
- **FR-010**: Unreliable frames (`TELEMETRY`, `STATUS`) MUST be delivered without ACK and without
  duplicate filtering.
- **FR-011**: The receiver MUST keep counters: frames applied, duplicates, NACKs sent.

**Endpoint and time**

- **FR-012**: An endpoint MUST combine the streaming parser, one sender and one receiver over a
  single injected transport, so both directions run over one byte stream.
- **FR-013**: All timing MUST come from an injected clock; no component may read real time,
  sleep or use threads.
- **FR-014**: Resetting an endpoint (new connection) MUST abort the in-flight frame (report
  failure), clear the parser and the receiver's duplicate state, and restart `SEQ` at 0.

**Fault-injection link (test support)**

- **FR-015**: The in-memory link MUST carry packets in both directions with a configurable
  delay and independent probabilities for drop, duplicate, reorder and single-bit corruption,
  driven by a seeded deterministic generator (identical results on Clang and GCC).
- **FR-016**: The link MUST count packets sent, dropped, duplicated, reordered and corrupted.

**Tests and documentation**

- **FR-017**: Tests MUST cover every acceptance scenario and edge case above with fixed seeds.
- **FR-018**: The 4 KB / 30% loss test MUST print and assert the exact retransmission count for
  its seed, and the README and `docs/protocol.md` MUST state that result and the link model.
- **FR-019**: `docs/protocol.md` and `docs/state-machines.md` MUST be updated with the duplicate
  rule, the `SEQ` of unreliable frames, NACK handling, defaults and the reset behaviour.

### Key Entities

- **Reliable sender**: in-flight frame copy, `SEQ`, retry count, deadline, counters.
- **Receiver duplicate state**: last accepted `SEQ` (or none after reset).
- **Endpoint**: parser + sender + receiver over one transport.
- **Faulty link**: two directional queues of timed packets with fault probabilities and counters.

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001**: A 4,096-byte transfer over a link losing 30% of packets in each direction arrives
  byte-for-byte intact, with the retransmission count reported and asserted for the fixed seed.
- **SC-002**: With drop, duplicate, reorder and corruption all enabled, 100% of the transfers in
  the test arrive intact and no reliable frame is applied twice.
- **SC-003**: Every transition of the reliable-transfer state machine in
  `docs/state-machines.md`, including `FAILED`, is exercised by at least one test.
- **SC-004**: All results are identical on every run and on Clang and GCC.
- **SC-005**: The feature's tests run in under 5 seconds (simulated time, not wall-clock).

## Assumptions

- Stop-and-wait with one frame in flight per direction (decision D4); no windowing.
- Duplicate detection holds as long as a stale copy is not delayed by more than 127 frames,
  which the link model guarantees (bounded delay).
- Application-level reassembly of the 4 KB uses `LOG_CHUNK` offsets; MTU-aware chunking,
  `CMD_GET_LOG` flow and the sensor state machine come in F3.
- The fault-injection link is test support (host only, may allocate); the core components it
  drives stay allocation-free.
