# Protocol specification (draft v0.1)

> Draft. Field sizes and message types will be refined during spec-driven development
> (`specs/`). Any change here must update the encoder/decoder tests in the same commit.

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
| `0x7E` | `ACK` | both | `acked_seq:u8` |
| `0x7F` | `NACK` | both | `nacked_seq:u8`, `reason:u8` |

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
| `state > 4`; `on` or `fan_on` not `0`/`1`; `LOG_CHUNK` `offset + data bytes > total_len`; `NACK` reason outside `0x01..0x05` | `0x04` invalid value |

A `LOG_CHUNK` with no data bytes is valid when `offset <= total_len`; it reports an empty log
(`total_len = 0`). Senders apply the same checks before encoding.

## Reliability rules (draft)

- Every command and every `LOG_CHUNK` must be acknowledged. Telemetry is fire-and-forget.
- Sender keeps one frame in flight (stop-and-wait) in v0.1. Timeout → retransmit with the
  **same** `SEQ`. After `N` retries the transfer fails and the state machine reports it.
- Receiver remembers the last accepted `SEQ` per direction: a duplicate is ACKed again but not
  re-applied (idempotent).
- The streaming parser resynchronizes by scanning for the next `SOF` after any invalid frame
  (see "Streaming parser and resynchronization").

## Human-readable form

The CLI prints one line per frame:

```
CMD SET_THRESHOLD seq=12 value=350ppm crc=OK
TELEMETRY seq=40 ppm=180 state=MONITORING uptime=3605s crc=OK
NACK seq=41 nacked=12 reason=BAD_CRC crc=OK
```

## BLE mapping

Custom 128-bit service `24AC5FA0-0C71-4872-A05F-17D09B4B597A`.

| Characteristic | UUID | Properties | Carries |
|---|---|---|---|
| `telemetry` | `F85F4E06-F919-4E55-8378-BC555C002308` | notify | `TELEMETRY` frames |
| `command` | `E2B3AA66-0E49-42C7-9865-412059F341AE` | write | app → device frames |
| `response` | `AAF9A53A-F5B1-4A7F-BDA7-2952E5E01DF4` | notify | `ACK`, `NACK`, `LOG_CHUNK` |
| `status` | `FFC04E30-313C-4784-A123-0F1D9C7D01EA` | read | `STATUS` frame |

Over UART the same frames are sent back to back on a single byte stream.
