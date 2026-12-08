# Contract: public C++ API (namespace `bsn`)

All functions are `noexcept`, allocation-free and report errors through return values.

## `bsn/protocol.hpp`

```cpp
inline constexpr std::uint8_t kSof = 0xA5;
inline constexpr std::uint8_t kVersion = 0x01;
inline constexpr std::size_t kHeaderSize = 6;
inline constexpr std::size_t kCrcSize = 2;
inline constexpr std::size_t kFrameOverhead = kHeaderSize + kCrcSize;  // 8
inline constexpr std::size_t kMaxPayload = 506;                        // 517 - 3 - 8
inline constexpr std::size_t kMaxFrameSize = kMaxPayload + kFrameOverhead;

enum class MsgType : std::uint8_t { Telemetry = 0x01, Status = 0x02, CmdSetThreshold = 0x10,
  CmdFan = 0x11, CmdSilenceAlarm = 0x12, CmdGetLog = 0x13, LogChunk = 0x20, Ack = 0x7E,
  Nack = 0x7F };
enum class NackReason : std::uint8_t { BadCrc = 0x01, UnknownType = 0x02, BadLength = 0x03,
  InvalidValue = 0x04, Busy = 0x05 };
enum class SensorState : std::uint8_t { Idle = 0, Monitoring = 1, Alarm = 2, Venting = 3,
  Cooldown = 4 };

bool is_known_type(std::uint8_t type) noexcept;
```

## `bsn/frame.hpp`

```cpp
struct FrameView {
  std::uint8_t type;             // raw TYPE byte, may be unknown
  std::uint8_t seq;
  const std::uint8_t* payload;   // non-owning; nullptr allowed when len == 0
  std::uint16_t len;
};

enum class EncodeStatus : std::uint8_t { Ok, BufferTooSmall, PayloadTooLarge, InvalidValue };
struct EncodeResult { EncodeStatus status; std::size_t size; };  // size = bytes written on Ok, else 0

enum class DecodeStatus : std::uint8_t { Ok, Incomplete, BadSof, BadVersion, BadLength, BadCrc,
  TrailingBytes };

// Writes SOF..CRC into out[0..size). Nothing is written when status != Ok.
EncodeResult encode_frame(std::uint8_t type, std::uint8_t seq, const std::uint8_t* payload,
                          std::size_t len, std::uint8_t* out, std::size_t cap) noexcept;

// Decodes exactly one frame occupying the whole buffer. `out.payload` points into `data`.
DecodeStatus decode_frame(const std::uint8_t* data, std::size_t len, FrameView& out) noexcept;
```

## `bsn/parser.hpp`

```cpp
class FrameSink {
 public:
  virtual void on_frame(const FrameView& frame) = 0;  // view valid only during the call
 protected:
  ~FrameSink() = default;
};

struct ParserStats {
  std::uint32_t frames = 0;
  std::uint32_t bytes_discarded = 0;
  std::uint32_t bad_version = 0;
  std::uint32_t bad_length = 0;
  std::uint32_t bad_crc = 0;
};

class FrameParser {
 public:
  void feed(const std::uint8_t* data, std::size_t len, FrameSink& sink) noexcept;
  void reset() noexcept;                 // drops the partial frame; stats kept
  const ParserStats& stats() const noexcept;
  std::size_t pending() const noexcept;  // bytes currently buffered
};
```

Behaviour: see spec FR-004..FR-009 and research R1/R3. `bytes_discarded` counts every byte
removed from the stream without being part of a delivered frame (garbage and rejected `SOF`s;
bytes after a rejected `SOF` are rescanned, so they are counted only if they end up discarded).

## `bsn/messages.hpp`

```cpp
struct Telemetry { std::uint16_t ppm; SensorState state; std::uint32_t uptime_s; };
struct Status { std::uint16_t fw_version; std::uint16_t threshold_ppm; bool fan_on; };
struct CmdSetThreshold { std::uint16_t threshold_ppm; };
struct CmdFan { bool on; };
struct CmdSilenceAlarm {};
struct CmdGetLog {};
struct LogChunk { std::uint16_t total_len; std::uint16_t offset; const std::uint8_t* data;
                  std::uint16_t data_len; };
struct Ack { std::uint8_t acked_seq; };
struct Nack { std::uint8_t nacked_seq; NackReason reason; };

struct Message {
  MsgType type;
  union { Telemetry telemetry; Status status; CmdSetThreshold set_threshold; CmdFan fan;
          CmdSilenceAlarm silence_alarm; CmdGetLog get_log; LogChunk log_chunk; Ack ack;
          Nack nack; };
};

enum class PayloadError : std::uint8_t { Ok, UnknownType, BadLength, InvalidValue };
NackReason to_nack_reason(PayloadError e) noexcept;  // precondition: e != Ok

// Validates fields (same rules as decode) and encodes a full frame.
EncodeResult encode_message(const Message& msg, std::uint8_t seq, std::uint8_t* out,
                            std::size_t cap) noexcept;

// Interprets a frame's payload. On error `out` is unspecified.
PayloadError decode_message(const FrameView& frame, Message& out) noexcept;
```

Factory helpers (`make_telemetry(...)` etc.) are allowed for test readability.
