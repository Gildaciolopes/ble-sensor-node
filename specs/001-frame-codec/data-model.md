# Data Model: Frame Codec and Streaming Parser

## Constants (`bsn/protocol.hpp`)

| Name | Value |
|---|---|
| `kSof` | `0xA5` |
| `kVersion` | `0x01` |
| `kHeaderSize` | 6 (`SOF VER TYPE SEQ LEN_LO LEN_HI`) |
| `kCrcSize` | 2 |
| `kFrameOverhead` | 8 |
| `kMaxPayload` | 506 |
| `kMaxFrameSize` | 514 |

## Enums

- `MsgType : uint8_t` — `Telemetry=0x01, Status=0x02, CmdSetThreshold=0x10, CmdFan=0x11,
  CmdSilenceAlarm=0x12, CmdGetLog=0x13, LogChunk=0x20, Ack=0x7E, Nack=0x7F`.
- `NackReason : uint8_t` — `BadCrc=0x01, UnknownType=0x02, BadLength=0x03, InvalidValue=0x04,
  Busy=0x05`.
- `SensorState : uint8_t` — `Idle=0, Monitoring=1, Alarm=2, Venting=3, Cooldown=4`.

## Frame

`FrameView { uint8_t type; uint8_t seq; const uint8_t* payload; uint16_t len; }` — `type` is the
raw byte (may be unknown). Non-owning.

## Payloads (fixed sizes, little-endian)

| Struct | Fields | Size | Validation |
|---|---|---|---|
| `Telemetry` | `ppm:u16`, `state:SensorState`, `uptime_s:u32` | 7 | `state <= 4` |
| `Status` | `fw_version:u16`, `threshold_ppm:u16`, `fan_on:bool` | 5 | `fan_on` byte ∈ {0,1} |
| `CmdSetThreshold` | `threshold_ppm:u16` | 2 | — |
| `CmdFan` | `on:bool` | 1 | byte ∈ {0,1} |
| `CmdSilenceAlarm` | — | 0 | — |
| `CmdGetLog` | — | 0 | — |
| `LogChunk` | `total_len:u16`, `offset:u16`, `data:const uint8_t*`, `data_len:u16` | 4 + n, n ≤ 502 | `offset + data_len <= total_len` |
| `Ack` | `acked_seq:u8` | 1 | — |
| `Nack` | `nacked_seq:u8`, `reason:NackReason` | 2 | `reason ∈ 0x01..0x05` |

`Message { MsgType type; union { ... } }` holds exactly one payload.

## Results

- `EncodeStatus { Ok, BufferTooSmall, PayloadTooLarge, InvalidValue }` + written size.
- `DecodeStatus { Ok, Incomplete, BadSof, BadVersion, BadLength, BadCrc, TrailingBytes }` for
  single-buffer decode.
- `PayloadError { Ok, UnknownType, BadLength, InvalidValue }`; `to_nack_reason()` maps the three
  errors to `0x02/0x03/0x04`.

## Parser state

- Buffer `std::array<uint8_t, kMaxFrameSize>` + fill count.
- `ParserStats { frames, bytes_discarded, bad_version, bad_length, bad_crc }` (u32 each,
  saturating not required).
- Transitions: `HUNT` (buffer empty, discard non-`SOF`) → `HEADER` (collecting 6 bytes, `VER`
  checked at 2, `LEN` at 6) → `BODY` (until `8 + LEN`) → deliver or reject → rescan → `HUNT`.
