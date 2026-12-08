# Tasks: Reliable Transfer and Fault Injection

**Input**: `specs/002-reliable-transfer/` (spec, plan, contracts/core-api.md)

**Gate for every task**: `make build && make test && make lint`; before the PR also
`make test-linux` and `make firmware`.

## Phase 1: Foundational

- [x] T001 Create `core/include/bsn/clock.hpp` and `core/include/bsn/transport.hpp` per contract

## Phase 2: User Story 1 — reliable delivery (P1)

- [ ] T002 [US1] Write `core/tests/reliable_test.cpp` (sender alone, recording fake transport +
  fake clock): send → ACK → Delivered once; Busy while in flight; NotReliable for TELEMETRY;
  timeout → identical bytes resent; deadline exactly at `now` fires; NACK → immediate resend;
  N retries → Failed exactly once, back to Idle; link_lost → Failed; stale/foreign ACK ignored;
  SEQ wraps 255 → 0; reset → SEQ 0; wrap-safe clock near `0xFFFFFFFF`; stats
- [ ] T003 [US1] Implement `core/include/bsn/reliable.hpp` + `core/src/reliable.cpp`
- [ ] T004 [US1] Write `core/tests/endpoint_test.cpp` (two endpoints, scripted in-test link that
  can drop/duplicate specific packets): command applied once + Delivered; lost frame → resent;
  lost ACK → duplicate ACKed, not re-applied; late duplicate after next frame → ACKed, not
  applied; invalid payload (e.g. `CMD_FAN on=2` injected as raw bytes) → NACK `0x04`, not
  applied; unknown type → NACK `0x02`; TELEMETRY delivered without ACK; ACK/NACK frames echo
  SEQ; both directions in flight at once; reset clears duplicate state and aborts in-flight
- [ ] T005 [US1] Implement `core/include/bsn/endpoint.hpp` + `core/src/endpoint.cpp`

## Phase 3: User Story 2 — fault-injection link (P1)

- [ ] T006 [P] [US2] Write `core/tests/fault_link_test.cpp`: each fault alone at 1,000,000 ppm
  (drop all, duplicate twice, one bit flipped, reorder overtakes), delay respected, counters,
  same seed → identical delivery log
- [ ] T007 [P] [US2] Implement `core/tests/support/fault_link.hpp` (`FakeClock`, `FaultyLink`)

## Phase 4: User Story 3 — 4 KB over a lossy link (P1)

- [ ] T008 [US3] Write `core/tests/transfer_test.cpp`: 4,096 bytes as 32 `LOG_CHUNK`s of 128 bytes,
  30% drop both directions, `max_retries` 12, 1 ms simulated steps; reassembled bytes equal,
  every chunk applied once, retransmissions printed (`RecordProperty` + stdout) and asserted;
  second scenario with drop 10% + duplicate 10% + reorder 10% + corrupt 5%; SEQ wrap scenario
  (> 256 frames)
- [ ] T009 Update `docs/protocol.md` (reliability rules: reliable types, unreliable SEQ, duplicate
  rule, NACK handling, defaults, reset) and `docs/state-machines.md` (sender diagram notes)
- [ ] T010 README: tick "Reliable transfer" and "Fault-injection link + tests" with the measured
  retransmission count (after CI is green)

## Dependencies

T001 → {T002–T005, T006–T007 in parallel} → T008 → T009 → T010
