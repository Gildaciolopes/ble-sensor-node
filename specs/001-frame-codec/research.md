# Research: Frame Codec and Streaming Parser

## R1. Resynchronization strategy

- **Decision**: the parser keeps the bytes of the current candidate frame (starting at `SOF`) in
  a fixed buffer. On any rejection it drops exactly one byte (the rejected `SOF`), shifts the
  rest down and rescans for the next `SOF` within the buffered bytes before reading more input.
- **Rationale**: a corrupted or truncated frame may declare a length that swallows the next
  valid frames. Skipping the declared length would lose them; rescanning from `SOF + 1` finds
  every frame that starts after the bad start byte (FR-006). Cost is bounded by one max frame.
- **Alternatives**: skip `LEN` bytes (loses frames after truncation); COBS/byte stuffing (changes
  the documented wire format, more overhead; rejected for v0.1).

## R2. Delivering frames

- **Decision**: a `FrameSink` interface (`virtual void on_frame(const FrameView&)`) passed to
  `feed()`. The view points into the parser buffer and is valid only during the call.
- **Rationale**: one input byte can complete several frames after a rescan, so a "one frame per
  push" pull API is insufficient. A virtual interface avoids `std::function` (may allocate) and
  keeps the implementation in a `.cpp`.
- **Alternatives**: template callback (header-only, code bloat on MCU); queue of frames (memory).

## R3. Validation order inside the parser

- **Decision**: `VER` is checked as soon as 2 bytes are buffered, `LEN` as soon as 6 are,
  CRC when `8 + LEN` are. Reject early so a bad header never waits for a long payload.
- **Rationale**: early rejection keeps latency low and limits how much a false `SOF` delays
  recovery.

## R4. Typed messages without allocation or exceptions

- **Decision**: one plain struct per payload, and a `Message` struct holding `MsgType type` plus
  a union of the nine payload structs (all trivially copyable). `LogChunk` holds a non-owning
  pointer + length into the frame. Results are enums (`PayloadError`, `EncodeStatus`,
  `DecodeStatus`).
- **Rationale**: `std::variant` access can throw (`bad_variant_access`), which conflicts with the
  exception-free rule and builds with `-fno-exceptions` on embedded targets.

## R5. Deterministic randomness in tests

- **Decision**: a SplitMix64 generator implemented in `core/tests/test_util.hpp`; bounded values
  via `next() % n` (bias irrelevant for tests).
- **Rationale**: `std::mt19937` is portable, but `std::uniform_int_distribution` is not: libc++
  and libstdc++ produce different sequences, which would break SC-003.

## R6. Fuzz damage model

- **Decision**: per frame, with fixed seed: ~75% intact; otherwise one of: (a) flip one bit in a
  byte other than `SOF` (CRC-16 detects every single-bit error, so never a false accept);
  (b) truncate (cut 1..size−1 trailing bytes); (c) prepend 1..32 garbage bytes, which include
  `0xA5`. Expected output = list of intact frames; damaged frames must never be delivered.
- **Rationale**: matches SC-002. Truncation and garbage can, with probability ≈ 2⁻¹⁶ per event,
  forge a CRC-valid frame; the seed is fixed, so the run is deterministic, and the limit is
  documented (spec Assumptions).

## R7. Maximum payload

- **Decision**: `kMaxPayload = 506` (517 − 3 − 8), `kMaxFrameSize = 514`.
- **Rationale**: the largest frame fits one BLE notification at maximum MTU; bounds parser RAM.
