# Feature Specification: Command result in the ACK

**Feature Branch**: `012-ack-result`

**Created**: 2026-12-09

**Status**: Draft

**Input**: Owner: "F8": the improvement noted after F6. Today an `ACK` means "delivered and valid",
not "applied" (ACK ≠ accepted). The app shows "delivered" for a `CMD_FAN on=1` sent in IDLE even
though the device refused it. The ACK should carry what the device did with the command.

## Clarifications

### Session 2026-12-09

- Q: Where does the result travel? → A: In the `ACK` payload, which grows from `acked_seq:u8` to
  `acked_seq:u8, result:u8` (fixed 2 bytes). No new message type: the result must arrive exactly
  when delivery is confirmed, through the same retransmission rules.
- Q: Which result codes? → A: `0x00 OK` (applied; also every `LOG_CHUNK` ACK and a `CMD_GET_LOG`
  that starts a transfer), `0x01 REJECTED_STATE` (not allowed in the current sensor state: `FAN
  on=1` or `SILENCE_ALARM` outside ALARM), `0x02 REJECTED_VALUE` (a value the device never
  accepts: threshold ≤ hysteresis, `FAN on=0`), `0x03 BUSY` (`CMD_GET_LOG` while a transfer runs).
  Any other code is an invalid value (`0x04`).
- Q: What does a duplicate get? → A: The same result as the original: the receiver stores the
  result next to the last accepted `SEQ` and re-ACKs with it. A retransmitted command is still
  applied once, and the app sees the true outcome even if the first ACK was lost.
- Q: Does a NACK change? → A: No. NACK still means "not delivered / invalid payload, retry or
  give up". A refused command is delivered and valid, so it is ACKed with a rejection code and
  never retransmitted.
- Q: Version byte? → A: `VER` stays `0x01`: the protocol is a draft (docs say so), every peer in
  this repository is built from the same core, and there are no deployed devices. The change is
  recorded in `docs/protocol.md` as draft 0.2; `VER` is bumped from the first stable release on.
  An older peer would drop a 2-byte ACK as bad length (commands then fail after retries). The C
  API version goes to `0.7.0` (callback signature change).
- Q: Order on the wire? → A: The receiver now runs the handler before sending the ACK (it needs
  the result). Handlers never write to the transport (the device starts a log transfer in the
  handler but sends chunks from `poll`), so the ACK still precedes any reply frame.
- Q: What does the app show? → A: "applied", "rejected: not allowed in this state", "rejected:
  invalid value", "rejected: busy", or "failed" (retries exhausted). The status is still re-read
  after a delivered command.

## User Scenarios & Testing

### User Story 1 - Know whether a command took effect (Priority: P1)

The owner taps Fan on while the device is MONITORING and the app says "rejected: not allowed in
this state" instead of "delivered".

**Acceptance Scenarios**:

1. **Given** READY and the device in MONITORING, **When** the user sends `FAN on`, **Then** the
   outcome is "rejected: not allowed in this state" and the fan stays off.
2. **Given** READY, **When** the user sets the threshold to 400, **Then** the outcome is
   "applied" and the status shows 400.
3. **Given** READY, **When** a threshold at or below the hysteresis is sent, **Then** the outcome
   is "rejected: invalid value".
4. **Given** the device in ALARM, **When** the user sends `FAN on`, **Then** "applied" and the
   state goes to VENTING.
5. **Given** a log transfer running, **When** another `GET_LOG` arrives, **Then** the ACK says
   BUSY.

### User Story 2 - Result survives a lost ACK (Priority: P1)

**Acceptance Scenarios**:

1. **Given** a rejected command whose first ACK is dropped, **When** the app retransmits, **Then**
   the device does not re-apply it and re-ACKs with the same rejection code.
2. **Given** a lossy link (fault-injection tests), **When** commands with every result are sent,
   **Then** each outcome reported to the app equals the device's decision.

### User Story 3 - Readable everywhere (Priority: P2)

`bsn-decode`, the firmware's serial lines and the simulators show the result
(`ACK seq=5 acked=5 result=REJECTED_STATE crc=OK`).

### Edge Cases

- ACK with 1 byte or 3 bytes: bad length (`0x03`), dropped by the receiver (ACKs are not NACKed).
- ACK with result `0x04..0xFF`: invalid value, dropped.
- Reset/disconnect clears the stored result with the last `SEQ`.
- `LOG_CHUNK` ACKs from the app carry `OK`; the device ignores the result of a chunk ACK.

## Requirements

- **FR-001**: Core: `AckResult` enum, `Ack{acked_seq, result}`, `make_ack(seq, result)`, decode
  and encode with validation; `MessageHandler::on_message` returns an `AckResult` (ignored for
  unreliable messages); `Endpoint` runs the handler, then ACKs with its result, and re-ACKs
  duplicates with the stored result; `ReliableSender` keeps the result of the ACK that delivered
  the frame (`last_result()`), read by listeners in `on_outcome`.
- **FR-002**: Sensor commands report `Accepted`, `RejectedState` or `RejectedValue`; the device
  maps them (and GET_LOG busy) to `AckResult`.
- **FR-003**: Human-readable form: `ACK seq=N acked=M result=OK|REJECTED_STATE|REJECTED_VALUE|BUSY
  crc=OK`; CLI golden files updated.
- **FR-004**: C API: `on_command_outcome(ctx, seq, delivered, result)`, `BSN_RESULT_*` constants,
  `bsn_ack_result_name`, version `0.7.0`; C and C++ tests.
- **FR-005**: Swift: `CommandOutcome.result`, controller and tests; iOS app shows the outcome
  text; sim-macos and firmware build and show the new ACK line.
- **FR-006**: `docs/protocol.md` (ACK payload, result table, "ACK ≠ accepted" paragraph rewritten,
  duplicate rule, draft 0.2 note), `docs/state-machines.md` if command wording changes, READMEs,
  Wokwi scenario asserts `result=OK`.

## Success Criteria

- **SC-001**: Every command outcome shown by the app matches what the device did (tests for each
  code, on a perfect and a lossy link).
- **SC-002**: A rejected command is never retransmitted and never applied twice.
- **SC-003**: All gates green: C++ (macOS, Linux), firmware + Wokwi, Swift, iOS build; hardware
  claim re-verified by the HIL UI test on the owner's iPhone before the README says so.
