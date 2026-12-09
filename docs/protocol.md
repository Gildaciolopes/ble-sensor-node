# Protocol specification (draft v0.2)

> Draft. Field sizes and message types will be refined during spec-driven development
> (`specs/`). Any change here must update the encoder/decoder tests in the same commit.
>
> **Draft 0.2** (spec `012-ack-result`): `ACK` carries a result byte (2-byte payload instead of 1).
> `VER` stays `0x01` while the protocol is a draft: every peer in this repository is built from
> the same core and there are no deployed devices. `VER` is bumped on incompatible changes from
> the first stable release on. A draft 0.1 peer drops a 2-byte `ACK` as bad length, so its
> commands would fail after the retries.

## Goals

1. Detect corruption end to end, on every transport (BLE and UART).
2. Recover from lost, duplicated and reordered frames without user action.
3. Move payloads larger than one BLE packet (MTU-aware chunking).
4. Be easy to decode by a human: every frame type has a fixed, documented layout.

BLE already has a link-layer CRC and retransmissions, so why add our own? Because the same
protocol also runs over UART (Wokwi simulator, debug port), where nothing protects the bytes,
and because the application must survive disconnects in the middle of a transfer, which the
link layer cannot fix. The fault-injection tests exercise exactly these cases.

## Frame layout

All multi-byte integers are **little-endian**.

| Offset | Size | Field | Notes |
|---:|---:|---|---|
| 0 | 1 | `SOF` | Start of frame, always `0xA5` |
| 1 | 1 | `VER` | Protocol version, `0x01` |
| 2 | 1 | `TYPE` | Message type (table below) |
| 3 | 1 | `SEQ` | Sequence number, wraps 255 → 0 |
| 4 | 2 | `LEN` | Payload length in bytes |
| 6 | `LEN` | `PAYLOAD` | Type-specific |
| 6+`LEN` | 2 | `CRC` | CRC-16/CCITT-FALSE over `VER..PAYLOAD` (SOF excluded) |

Overhead: 8 bytes. Maximum payload: **506 bytes** (`kMaxPayload`), so the largest frame (514
bytes) fits one BLE notification at the largest `ATT_MTU` (517 − 3 ATT header − 8). A smaller
negotiated MTU is handled by chunking (`LOG_CHUNK`), never by the framing layer. A header with
`LEN > 506` is invalid.

### CRC

CRC-16/CCITT-FALSE: polynomial `0x1021`, initial value `0xFFFF`, no reflection, no final XOR.
Check value: `crc16("123456789") == 0x29B1`.

A 16-bit CRC detects every single-bit error and every burst up to 16 bits, but a random
corruption still passes with probability about 2⁻¹⁶. That residual risk is accepted for v0.1.

### Streaming parser and resynchronization

Receivers feed bytes in pieces of any size. The parser keeps at most one frame (514 bytes) and:

1. Discards bytes until it sees `SOF`.
2. Rejects the candidate as soon as `VER != 0x01` (2 bytes buffered) or `LEN > 506` (6 bytes
   buffered), without waiting for the payload.
3. When `8 + LEN` bytes are buffered, checks the CRC: match → the frame is delivered; mismatch →
   rejected.
4. After any rejection it drops **only the rejected `SOF` byte** and rescans the bytes it had
   already buffered for the next `SOF`. A corrupted or truncated frame that declares a long
   `LEN` therefore never swallows the valid frames that follow it. They are delayed until the
   bogus candidate's `8 + LEN` bytes have arrived (at most 514), then recovered by the rescan.

The parser checks framing only. A frame with a valid CRC and an unknown `TYPE` is delivered,
so the receiver still knows its `SEQ` and can reply `NACK` with reason `0x02`. The parser has no
clock: on disconnect its owner resets it, dropping any partial frame. It counts delivered
frames, discarded bytes and rejections by reason (bad version, bad length, bad CRC).

## Message types (draft)

| Code | Name | Direction | Payload |
|---|---|---|---|
| `0x01` | `TELEMETRY` | device → app | `ppm:u16`, `state:u8`, `uptime_s:u32` |
| `0x02` | `STATUS` | device → app | `fw_version:u16`, `threshold_ppm:u16`, `fan_on:u8` |
| `0x10` | `CMD_SET_THRESHOLD` | app → device | `threshold_ppm:u16` |
| `0x11` | `CMD_FAN` | app → device | `on:u8` |
| `0x12` | `CMD_SILENCE_ALARM` | app → device | (empty) |
| `0x13` | `CMD_GET_LOG` | app → device | (empty) |
| `0x20` | `LOG_CHUNK` | device → app | `total_len:u16`, `offset:u16`, `bytes[...]` |
| `0x7E` | `ACK` | both | `acked_seq:u8`, `result:u8` |
| `0x7F` | `NACK` | both | `nacked_seq:u8`, `reason:u8` |

ACK results (what the receiver did with the delivered, valid frame): `0x00` OK (applied; every
`LOG_CHUNK` ACK and a `CMD_GET_LOG` that starts a transfer), `0x01` rejected: state (not allowed in
the current sensor state), `0x02` rejected: value (a value the device never accepts), `0x03` busy
(a log transfer is already running).

NACK reasons: `0x01` bad CRC, `0x02` unknown type, `0x03` bad length, `0x04` invalid value,
`0x05` busy.

Sensor state codes (`TELEMETRY.state`): `0` `IDLE`, `1` `MONITORING`, `2` `ALARM`, `3` `VENTING`,
`4` `COOLDOWN`.

### Payload validation

Every payload has a fixed size, except `LOG_CHUNK` (4 bytes + 0..502 data bytes). A receiver
interprets a delivered frame and rejects it with exactly one reason, which is the `NACK` reason
it replies with:

| Check | Reason |
|---|---|
| `TYPE` not in the table above | `0x02` unknown type |
| Payload size differs from the type's size (`LOG_CHUNK`: fewer than 4 bytes) | `0x03` bad length |
| `state > 4`; `on` or `fan_on` not `0`/`1`; `LOG_CHUNK` `offset + data bytes > total_len`; `ACK` result above `0x03`; `NACK` reason outside `0x01..0x05` | `0x04` invalid value |

A `LOG_CHUNK` with no data bytes is valid when `offset <= total_len`; it reports an empty log
(`total_len = 0`). Senders apply the same checks before encoding.

## Commands and device behaviour

An `ACK` confirms that the command was delivered with a valid payload, and its `result` says
what the device did with it. The sensor state machine decides; a rejected command changes
nothing, is counted, is **not** retransmitted (it was delivered), and its result reaches the app
in the same `ACK`. A `NACK` still means "not delivered or invalid payload": the sender retries.

| Command | Accepted when (`result` OK) | Otherwise |
|---|---|---|
| `CMD_SET_THRESHOLD` | any state, if `threshold_ppm > hysteresis_ppm` | `0x02` rejected: value |
| `CMD_FAN on=1` | only in `ALARM` (→ `VENTING`) | `0x01` rejected: state |
| `CMD_FAN on=0` | never: the fan is driven by the state machine for safety | `0x02` rejected: value |
| `CMD_SILENCE_ALARM` | only in `ALARM` (buzzer off, fan unchanged) | `0x01` rejected: state |
| `CMD_GET_LOG` | any state, unless a log transfer is already running | `0x03` busy |

The receiver runs its handler before sending the `ACK`, because the `ACK` carries the handler's
result. Handlers never write to the transport (the device starts a log transfer in the handler
and sends its chunks from `poll`), so the `ACK` still goes out before any reply frame. An app
that gets `BUSY` for its `CMD_GET_LOG` ends that download as failed at once.

The device sends `TELEMETRY` every second (`telemetry_ms`, default 1,000).

## Event log transfer

The device keeps the latest 64 sensor transitions in a ring buffer. Each record is 8 bytes,
little-endian: `uptime_s:u32`, `from:u8`, `to:u8`, `ppm:u16` (state codes as in `TELEMETRY`).
`CMD_GET_LOG` makes the device snapshot the log (oldest record first, at most 512 bytes) and send
it as reliable `LOG_CHUNK`s, one in flight at a time. An empty log is one `LOG_CHUNK` with
`total_len = 0`.

Data bytes per chunk are `min(ATT_MTU − 15, 502)`: 3 bytes of ATT header, 8 of frame overhead and
4 of `total_len` + `offset`. An `ATT_MTU` below 23 counts as 23. Over UART the maximum is used.

| `ATT_MTU` | Data bytes per chunk | Chunks for a full 512-byte log |
|---:|---:|---:|
| 23 (BLE default) | 8 | 64 |
| 185 (iOS typical) | 170 | 4 |
| 517 (maximum) | 502 | 2 |

A running transfer keeps its chunk size if the MTU changes. The app accepts chunks only in order
(`offset` equal to the bytes received so far, same `total_len`); anything else fails the
transfer, and a `total_len` larger than the app's buffer is reported as too large. The app also gives up when
no chunk arrives for `(max_retries + 2) × timeout` (3.5 s with the defaults), longer than the
device keeps retrying one chunk, so a device that abandoned the transfer never leaves the app
waiting.

The C API decodes the finished log for the apps: `bsn_log_record_count(len)` and
`bsn_log_record_at(data, len, i, &record)` (`parse_log_record` in the core), which fails on an
out-of-range index or an invalid state code.

## Reliability rules

- **Reliable frames**: every command (`CMD_*`) and every `LOG_CHUNK` must be acknowledged.
  `TELEMETRY`, `STATUS`, `ACK` and `NACK` are fire-and-forget.
- **Stop-and-wait** (v0.1): one reliable frame in flight per direction. A new send while waiting
  is refused as busy. Each new reliable frame takes the next `SEQ` (255 wraps to 0).
- **Timeout**: no matching `ACK` within the timeout (default **500 ms**) → retransmit the
  identical frame (same `SEQ`, same bytes). A `NACK` for the in-flight `SEQ` triggers the same
  retransmission at once. Both count as retries; after `N` retries (default **5**, so 6 attempts)
  the transfer fails and the owner is told. `ACK`/`NACK` for any other `SEQ` are ignored.
- **`SEQ` of unreliable frames**: `ACK` and `NACK` frames carry the `SEQ` they answer (also in
  their payload). `TELEMETRY` and `STATUS` use a separate rolling counter that never touches the
  reliable sequence.
- **Duplicates**: the receiver remembers the last accepted reliable `SEQ`. A frame whose `SEQ` is
  equal to it or up to 127 behind is a duplicate: it is ACKed again, with the **result stored for
  the last accepted frame**, but **not re-applied** (idempotent). So a lost `ACK` never changes
  the outcome the sender sees. Any other `SEQ`, normally `last + 1`, is applied. After a reset the first reliable
  frame is accepted whatever its `SEQ`.
- **Invalid payloads**: a reliable (or unknown-type) frame that passes the CRC but fails payload
  validation gets a `NACK` with the reason (`0x02`, `0x03`, `0x04`); it is not applied and does
  not update the last `SEQ`. A frame with a bad CRC is not answered (its `SEQ` cannot be
  trusted); the sender's timeout recovers it.
- **Reset / disconnect**: aborts the in-flight frame (reported as failed), clears the parser and
  the duplicate state, and restarts the sender's `SEQ` at 0.
- The streaming parser resynchronizes by scanning for the next `SOF` after any invalid frame
  (see "Streaming parser and resynchronization").
- Time comes from an injected clock; deadlines compare 32-bit milliseconds wrap-safely.

### Fault-injection link (tests)

Host tests connect two endpoints through an in-memory link. Each direction has a delay and
independent probabilities (integer parts per million, fixed seed) to drop a packet, flip one bit,
deliver it twice, or delay it so later packets overtake it. Results are identical on every run
and compiler.

Reference result (`core/tests/transfer_test.cpp`, fixed seed, 10 ms link delay, 100 ms timeout,
up to 12 retries): **4,096 bytes sent as 32 `LOG_CHUNK`s of 128 bytes over a link dropping 30% of
packets in each direction arrive intact, each chunk applied exactly once, after 42
retransmissions** (26 of 74 data packets and 16 of 48 ACKs lost; 4.84 s of simulated time).
`bsn-faultdemo` (`tools/demo/`, `make demo`) replays this run and prints every packet, so the
retransmissions can be watched; its full trace is a golden test.
The same transfer also completes under mixed faults (10% drop, 10% duplicate, 10% reorder,
5% bit corruption, five seeds), and a 300-frame transfer exercises the `SEQ` wrap.

## Human-readable form

`bsn-decode` (and `bsn::format_frame` in `core/include/bsn/format.hpp`, shared with the C API)
prints one line per frame, with no trailing spaces. Every line from a valid frame ends in `crc=OK`
because only frames with a good CRC reach the formatter.

| Type | Line |
|---|---|
| `TELEMETRY` | `TELEMETRY seq=40 ppm=180 state=MONITORING uptime=3605s crc=OK` |
| `STATUS` | `STATUS seq=1 fw=1.0 threshold=350ppm fan=ON crc=OK` |
| `CMD_SET_THRESHOLD` | `CMD SET_THRESHOLD seq=12 value=350ppm crc=OK` |
| `CMD_FAN` | `CMD FAN seq=13 on=1 crc=OK` |
| `CMD_SILENCE_ALARM` | `CMD SILENCE_ALARM seq=14 crc=OK` |
| `CMD_GET_LOG` | `CMD GET_LOG seq=255 crc=OK` |
| `LOG_CHUNK` | `LOG_CHUNK seq=7 total=10 offset=4 len=4 data=DEADBEEF crc=OK` |
| `ACK` | `ACK seq=41 acked=12 result=OK crc=OK` |
| `NACK` | `NACK seq=41 nacked=12 reason=BAD_CRC crc=OK` |
| unknown type | `UNKNOWN type=0x55 seq=3 len=2 crc=OK` |
| valid CRC, bad payload | `<NAME> seq=N payload=INVALID(BAD_LENGTH\|INVALID_VALUE) crc=OK` |
| rejected candidate (CLI only) | `INVALID reason=BAD_CRC` / `BAD_VERSION` / `BAD_LENGTH` |

- `fw` is `major.minor` from the high and low byte of `fw_version` (`0x0100` prints `1.0`); `fan`
  is `ON` or `OFF`.
- `state` is one of `IDLE MONITORING ALARM VENTING COOLDOWN`; ACK `result` is one of `OK
  REJECTED_STATE REJECTED_VALUE BUSY`; NACK `reason` is one of `BAD_CRC UNKNOWN_TYPE BAD_LENGTH
  INVALID_VALUE BUSY`.
- `LOG_CHUNK` `data` is the chunk bytes as uppercase hex without spaces (empty when `len=0`).
- `<NAME>` in the invalid-payload line is the same prefix as the valid line (`TELEMETRY`,
  `STATUS`, `CMD SET_THRESHOLD`, `CMD FAN`, `CMD SILENCE_ALARM`, `CMD GET_LOG`, `LOG_CHUNK`,
  `ACK`, `NACK`), for example `CMD FAN seq=6 payload=INVALID(INVALID_VALUE) crc=OK`.
- `INVALID reason=...` lines come from the parser's rejection hook (`FrameSink::on_reject`), one
  per rejected candidate, in stream order. They are printed by the CLI only.

## BLE mapping

Custom 128-bit service `24AC5FA0-0C71-4872-A05F-17D09B4B597A`.

| Characteristic | UUID | Properties | Carries |
|---|---|---|---|
| `telemetry` | `F85F4E06-F919-4E55-8378-BC555C002308` | notify | `TELEMETRY` frames |
| `command` | `E2B3AA66-0E49-42C7-9865-412059F341AE` | write | app → device frames |
| `response` | `AAF9A53A-F5B1-4A7F-BDA7-2952E5E01DF4` | notify | `ACK`, `NACK`, `LOG_CHUNK` |
| `status` | `FFC04E30-313C-4784-A123-0F1D9C7D01EA` | read | `STATUS` frame |

The device advertises the service UUID and a local name: `BSN-Sim` (macOS simulator) or
`BSN-ESP32` (ESP32 BLE build, in the scan response because name and UUID do not fit in 31 bytes). Outgoing
frames are mapped by `TYPE`: `TELEMETRY` → `telemetry`, `ACK` / `NACK` / `LOG_CHUNK` →
`response`, `STATUS` → `status` (served on read). One notification or write carries exactly one
frame. When CoreBluetooth's notification queue is full the device keeps packets in order and
retries when it is ready again; under prolonged pressure it drops the oldest telemetry first and
never drops a response. The first subscription to `telemetry` or `response` starts a session
(device link state reset) and `ATT_MTU` is taken as `maximumUpdateValueLength + 3`; when no central
is subscribed the session ends (in-flight transfer aborted).

Over UART the same frames are sent back to back on a single byte stream (firmware built with
`BSN_UART_HEX=0`). For the Wokwi simulator, whose serial monitor is text, the firmware is built
with `BSN_UART_HEX=1`: the frames, CRC and parser are unchanged, but each outgoing frame is
written as one text line `> <HEX>  # <human-readable form>`, and each input line is read with
the `bsn-decode` input rules (hex bytes, whitespace, `:` or `,` separators, `0x` prefixes, `#`
comments; CR, LF or CRLF end a line; a leading `>` is ignored, so an output line can be pasted
back). A line that is not whole hex bytes, or longer than 1100 characters, is answered with a
`# bad hex: …` line and not fed to the parser.
