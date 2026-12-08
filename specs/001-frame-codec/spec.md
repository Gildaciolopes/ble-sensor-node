# Feature Specification: Frame Codec and Streaming Parser

**Feature Branch**: `001-frame-codec`

**Created**: 2026-12-08

**Status**: Draft

**Input**: User description: "F1: Frame codec + streaming parser (core/). Encode/decode the frame
from docs/protocol.md, a byte-by-byte parser that resynchronizes on the next SOF after garbage,
bad CRC or a truncated frame, message types with typed payloads. Tests: round-trip, fixed byte
vectors, simple fuzz with a fixed seed."

## Clarifications

### Session 2026-12-08

- Q: Should a frame with a valid CRC but an unknown `TYPE` be dropped by the parser? → A: No.
  It is delivered as a frame; the type is rejected when the payload is interpreted, so the
  receiver still knows the `SEQ` and can answer NACK `0x02` (FR-010).
- Q: What is the protocol's maximum payload? → A: 506 bytes, a single constant derived from the
  largest BLE `ATT_MTU` (517 − 3 ATT header − 8 frame overhead); it also bounds parser memory.
- Q: Where does resynchronization restart after a rejected frame? → A: At the byte right after
  the rejected `SOF`, re-scanning already buffered bytes, never after the whole declared length
  (FR-006).
- Q: Is a `LOG_CHUNK` with zero data bytes valid? → A: Yes, if `offset <= total_len`; it is how
  an empty log (`total_len = 0`) is reported.

## User Scenarios & Testing *(mandatory)*

The "users" of this feature are the components built on top of the protocol core: the device
(macOS simulator, ESP32 firmware), the iOS app, the Linux decoder and the reliability layer of
the next feature. Each needs to turn messages into bytes and bytes back into messages, safely,
whatever the link does to those bytes.

### User Story 1 - Encode and decode a single frame (Priority: P1)

A sender builds a message (type, sequence number, typed payload) and gets the exact bytes defined
by `docs/protocol.md`. A receiver given those bytes gets back the same message, or a precise
reason why the bytes are not a valid frame.

**Why this priority**: Every other part of the system (reliability, chunking, the apps, the CLI)
depends on agreeing on the byte layout. Without it nothing can talk.

**Independent Test**: Encode one message of each type, compare with hand-computed byte vectors,
decode the bytes and compare with the original message.

**Acceptance Scenarios**:

1. **Given** a `CMD_SET_THRESHOLD` message with `SEQ=12` and `threshold_ppm=350`, **When** it is
   encoded, **Then** the output is exactly the documented byte vector, including a little-endian
   length and the CRC-16/CCITT-FALSE computed over `VER..PAYLOAD`.
2. **Given** the bytes of any valid frame, **When** they are decoded, **Then** the type, sequence
   number and every payload field equal the encoded values.
3. **Given** a frame whose CRC does not match, **When** it is decoded, **Then** decoding fails
   with the reason "bad CRC" and no message is produced.
4. **Given** an output buffer smaller than the encoded frame, **When** encoding is requested,
   **Then** encoding fails with "buffer too small" and writes nothing past the buffer.

---

### User Story 2 - Recover frames from a noisy byte stream (Priority: P1)

A receiver reading from a transport (UART, BLE notifications) feeds bytes in arbitrary pieces,
one byte or many at a time. It gets every valid frame exactly once, in order, even when the
stream contains garbage, corrupted frames or frames cut short, and it resumes at the next start
of frame without user action.

**Why this priority**: UART has no integrity protection and BLE packets can split a frame. A
parser that loses sync after one bad byte makes the whole link unreliable, which is the problem
this project exists to solve.

**Independent Test**: Feed a stream built from valid frames interleaved with garbage, corrupted
copies and truncated frames, in different piece sizes, and check that exactly the valid frames
come out, in order.

**Acceptance Scenarios**:

1. **Given** a valid frame split into pieces of any size (including one byte at a time),
   **When** the pieces are fed in order, **Then** exactly one frame is delivered, after its last
   byte.
2. **Given** random garbage bytes (including stray `0xA5` values) before a valid frame, **When**
   the stream is fed, **Then** the valid frame is delivered and the garbage is counted as
   discarded.
3. **Given** a frame with a corrupted byte followed by a valid frame, **When** the stream is fed,
   **Then** the corrupted frame is rejected as "bad CRC" and the following valid frame is
   delivered.
4. **Given** a truncated frame (header declares more bytes than are sent) followed by a valid
   frame, **When** the stream is fed, **Then** the valid frame is still delivered: the parser
   re-examines the bytes it had buffered instead of swallowing them.
5. **Given** a header with an unsupported version or a length above the protocol maximum,
   **When** it is fed, **Then** it is rejected immediately and the parser searches for the next
   start of frame from the byte after the rejected start byte.
6. **Given** a parser in the middle of a frame, **When** the owner resets it (e.g. on disconnect),
   **Then** the partial frame is dropped and the next byte is treated as a fresh stream.

---

### User Story 3 - Typed, validated message payloads (Priority: P2)

A component that receives a frame turns its payload into a typed message (telemetry, status,
commands, log chunk, ACK, NACK) with each field checked, and learns precisely why a payload is
rejected so it can answer with the matching NACK reason.

**Why this priority**: Correct framing is useless if the payload is misread. The rejection
reasons map directly to the NACK reasons the reliability layer (F2) will send.

**Independent Test**: For every message type, decode valid payloads, payloads of the wrong
length and payloads with out-of-range values, and check the result or the rejection reason.

**Acceptance Scenarios**:

1. **Given** a valid frame of an unknown type code, **When** its payload is interpreted, **Then**
   it is rejected as "unknown type" (maps to NACK `0x02`), while its sequence number is still
   available so the receiver can NACK it.
2. **Given** a `TELEMETRY` frame whose payload is not exactly 7 bytes, **When** it is
   interpreted, **Then** it is rejected as "bad length" (maps to NACK `0x03`).
3. **Given** a `CMD_FAN` frame with `on=2`, **When** it is interpreted, **Then** it is rejected as
   "invalid value" (maps to NACK `0x04`).
4. **Given** a `LOG_CHUNK` whose `offset` plus chunk size exceeds `total_len`, **When** it is
   interpreted, **Then** it is rejected as "invalid value".

---

### Edge Cases

- `LEN = 0` (e.g. `CMD_SILENCE_ALARM`, `CMD_GET_LOG`): a frame of exactly 8 bytes is valid.
- `LEN` equal to the maximum payload is accepted; `LEN` one above is rejected at header time.
- `SEQ = 255` encodes and decodes normally (wrap-around is the reliability layer's concern).
- A valid frame begins inside the bytes of a rejected frame (false `SOF` in garbage or a
  truncated frame): it must still be found.
- Two valid frames back to back with no gap, and a stream ending in the middle of a frame (the
  partial frame stays pending, nothing is delivered).
- A corrupted `SOF` byte: the frame is lost (cannot be found) but the next frame is delivered.
- The CRC bytes themselves are corrupted: rejected as "bad CRC".
- A stream of only `0xA5` bytes: no frame is delivered, the parser never stalls or overflows.

## Requirements *(mandatory)*

### Functional Requirements

**Frame encoding**

- **FR-001**: The codec MUST encode a message into the frame layout of `docs/protocol.md`:
  `SOF=0xA5`, `VER=0x01`, `TYPE`, `SEQ`, `LEN` (u16 little-endian), `PAYLOAD`, `CRC` (u16
  little-endian, CRC-16/CCITT-FALSE over `VER..PAYLOAD`).
- **FR-002**: Encoding MUST write into a caller-provided buffer, never allocate, and report
  "buffer too small" without writing past the buffer when it does not fit.
- **FR-003**: The maximum payload MUST be a single protocol constant of 506 bytes (largest BLE
  `ATT_MTU` 517 − 3 − 8); encoding a larger payload MUST fail.

**Frame decoding and streaming parser**

- **FR-004**: The parser MUST accept input in pieces of any size, from one byte up, and deliver
  each valid frame exactly once, in stream order, as soon as its last byte arrives.
- **FR-005**: The parser MUST reject a frame and resynchronize when: the version is not `0x01`;
  the declared length exceeds the maximum payload; or the CRC does not match.
- **FR-006**: After any rejection, the parser MUST resume the search for `SOF` at the byte right
  after the rejected `SOF`, re-examining bytes it had already buffered, so that no valid frame
  that starts after the rejected start byte is lost.
- **FR-007**: The parser MUST use bounded memory (at most one maximum-size frame) and never
  allocate while parsing.
- **FR-008**: The parser MUST keep counters of delivered frames, discarded bytes and rejections
  by reason (bad version, bad length, bad CRC), readable by its owner.
- **FR-009**: The parser MUST offer a reset that drops any partial frame (used on disconnect).
- **FR-010**: Framing validity MUST NOT depend on the message type: a frame with a correct CRC
  and an unknown type is delivered as a frame, and the type is checked when the payload is
  interpreted.

**Typed payloads**

- **FR-011**: The codec MUST support every message type in `docs/protocol.md` with its fixed
  payload layout: `TELEMETRY` (`ppm:u16`, `state:u8`, `uptime_s:u32`), `STATUS`
  (`fw_version:u16`, `threshold_ppm:u16`, `fan_on:u8`), `CMD_SET_THRESHOLD`
  (`threshold_ppm:u16`), `CMD_FAN` (`on:u8`), `CMD_SILENCE_ALARM` (empty), `CMD_GET_LOG` (empty),
  `LOG_CHUNK` (`total_len:u16`, `offset:u16`, `bytes[...]`), `ACK` (`acked_seq:u8`), `NACK`
  (`nacked_seq:u8`, `reason:u8`).
- **FR-012**: Interpreting a payload MUST fail with exactly one reason from a fixed set that maps
  one-to-one to NACK reasons: unknown type → `0x02`, bad length → `0x03`, invalid value → `0x04`.
- **FR-013**: Field validation MUST reject: `state` outside the sensor states (`0..4`: `IDLE`,
  `MONITORING`, `ALARM`, `VENTING`, `COOLDOWN`); boolean fields (`on`, `fan_on`) other than 0 or
  1; `LOG_CHUNK` with `offset + chunk size > total_len`; `NACK` reasons outside `0x01..0x05`.
- **FR-014**: Encoding a typed message and decoding its bytes MUST give back an equal message
  for every type (round-trip).
- **FR-015**: Every operation MUST report errors through return values; none may throw.

**Tests and documentation**

- **FR-016**: Tests MUST include fixed byte vectors for at least one frame of every message type,
  computed independently of the encoder under test.
- **FR-017**: Tests MUST include a fuzz test with a fixed seed that mixes valid frames with
  garbage, corrupted frames and truncated frames, fed in random piece sizes, and checks that
  exactly the valid frames are delivered in order.
- **FR-018**: `docs/protocol.md` MUST be updated in the same change with the maximum payload,
  the sensor state codes, the parser's resynchronization rule and the payload validation rules.

### Key Entities

- **Frame**: one unit on the wire: type, sequence number, payload bytes, integrity check.
- **Message**: the typed meaning of a frame's payload (one of the nine message types).
- **Parser**: a receiver-side object fed with bytes, holding at most one partial frame, emitting
  frames and keeping statistics.
- **Rejection reason**: framing reasons (bad version, bad length, bad CRC) and payload reasons
  (unknown type, bad length, invalid value), the latter mapping to NACK reason codes.

## Success Criteria *(mandatory)*

### Measurable Outcomes

- **SC-001**: 100% of the fixed byte vectors (at least one per message type) match the encoder
  output byte for byte, and decode back to the original message.
- **SC-002**: In the fixed-seed fuzz run of at least 10,000 frames with at least 20% of them
  damaged (garbage, corruption or truncation), 100% of the undamaged frames whose start byte is
  intact are delivered, in order, and 0 damaged frames are delivered as valid.
- **SC-003**: Results are identical on every run and on both supported compilers (Clang on macOS,
  GCC on Linux).
- **SC-004**: Every rejection reason (3 framing, 3 payload) is triggered by at least one test.
- **SC-005**: The full test suite for this feature runs in under 5 seconds on a laptop.

## Assumptions

- The frame layout, message codes and NACK reasons in `docs/protocol.md` (draft v0.1) are
  adopted as-is; only the additions listed in FR-018 are made.
- The maximum payload of 506 bytes is a protocol-wide constant; a smaller negotiated MTU is
  handled by chunking in F3, not by the parser.
- A random corruption that happens to keep the CRC valid (probability about 1 in 65,536) is an
  accepted limit of a 16-bit CRC; the fuzz test uses a seed and damage model where this does not
  occur, and the documentation states the limit.
- The parser has no clock: a stream that stops in the middle of a frame stays pending until more
  bytes or a reset arrive. Inter-byte timeouts belong to the transport owner.
- Out of scope: ACK/NACK handling, retransmission and duplicate detection (F2), chunked transfer
  and MTU negotiation (F3), the C API and CLI (F4).
