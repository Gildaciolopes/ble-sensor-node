# Contract: reliable transfer API (namespace `bsn`)

All core functions are `noexcept` and allocation-free.

## `bsn/clock.hpp`

```cpp
class Clock {
 public:
  virtual std::uint32_t now_ms() const noexcept = 0;
 protected:
  ~Clock() = default;
};
// Wrap-safe: true when `now` is at or after `deadline`.
constexpr bool time_reached(std::uint32_t now, std::uint32_t deadline) noexcept;
```

## `bsn/transport.hpp`

```cpp
class Transport {
 public:
  // Sends one complete frame. Returns false if the transport refused it (treated as lost).
  virtual bool write(const std::uint8_t* data, std::size_t len) noexcept = 0;
 protected:
  ~Transport() = default;
};
```

## `bsn/reliable.hpp`

```cpp
struct ReliableConfig {
  std::uint32_t timeout_ms = 500;
  std::uint8_t max_retries = 5;   // attempts = 1 + max_retries
};

enum class SendResult : std::uint8_t { Ok, Busy, NotReliable, InvalidMessage };
enum class TransferOutcome : std::uint8_t { Delivered, Failed };
enum class SenderState : std::uint8_t { Idle, WaitAck };

bool is_reliable(MsgType t) noexcept;  // CMD_* and LOG_CHUNK

class SenderListener {
 public:
  virtual void on_outcome(std::uint8_t seq, TransferOutcome outcome) = 0;
 protected:
  ~SenderListener() = default;
};

struct SenderStats { std::uint32_t sent, retransmissions, timeouts, nacks, delivered, failed; };

class ReliableSender {
 public:
  ReliableSender(Transport& t, const Clock& c, SenderListener& l, ReliableConfig cfg = {}) noexcept;
  SendResult send(const Message& msg) noexcept;      // encodes with next SEQ, writes, starts timer
  void on_ack(std::uint8_t seq) noexcept;            // ignored unless seq is in flight
  void on_nack(std::uint8_t seq, NackReason r) noexcept;  // in flight → immediate retransmit (retry)
  void poll() noexcept;                              // timeout → retransmit or Failed
  void link_lost() noexcept;                         // in flight → Failed
  void reset() noexcept;                             // link_lost() + next SEQ = 0
  SenderState state() const noexcept;
  std::uint8_t next_seq() const noexcept;
  const SenderStats& stats() const noexcept;
};
```

Retry accounting: each retransmission (timeout or NACK) increments `retries`; when a retry is
needed and `retries == max_retries`, the frame fails instead.

## `bsn/endpoint.hpp`

```cpp
class MessageHandler {
 public:
  virtual void on_message(std::uint8_t seq, const Message& msg) = 0;  // applied once
 protected:
  ~MessageHandler() = default;
};

struct ReceiverStats { std::uint32_t applied, duplicates, nacks_sent, dropped_invalid; };

class Endpoint final : private FrameSink {
 public:
  Endpoint(Transport& t, const Clock& c, MessageHandler& h, SenderListener& l,
           ReliableConfig cfg = {}) noexcept;
  void on_bytes(const std::uint8_t* data, std::size_t len) noexcept;  // from the transport
  SendResult send_reliable(const Message& msg) noexcept;
  SendResult send_unreliable(const Message& msg) noexcept;            // TELEMETRY / STATUS only
  void poll() noexcept;
  void link_lost() noexcept;
  void reset() noexcept;  // abort in-flight (Failed), clear parser + duplicate state, SEQ = 0
  const ReliableSender& sender() const noexcept;
  const ReceiverStats& receiver_stats() const noexcept;
  const ParserStats& parser_stats() const noexcept;
};
```

Duplicate rule (receiver), for a reliable frame that passed validation: if there is no last
`SEQ` (after construction or reset) → new. Otherwise `behind = uint8_t(last - seq)`:
`behind <= 127` (includes `seq == last`) → duplicate: ACK again, do not apply; else (includes the
expected `last + 1`) → new: apply, ACK, `last = seq`. Invalid payload → NACK with reason, `last`
unchanged, not applied.

## Test support: `core/tests/support/fault_link.hpp` (host only)

```cpp
struct FaultConfig {
  std::uint32_t drop_ppm = 0, duplicate_ppm = 0, reorder_ppm = 0, corrupt_ppm = 0;  // per million
  std::uint32_t delay_ms = 10;
};
struct LinkStats { std::uint32_t sent, dropped, duplicated, reordered, corrupted, delivered; };

class FakeClock final : public bsn::Clock { /* now_ms(), advance(ms), set(ms) */ };

class FaultyLink {
 public:
  FaultyLink(std::uint64_t seed, const bsn::Clock& clock, FaultConfig a_to_b, FaultConfig b_to_a);
  bsn::Transport& side_a();  // writes from A travel to B
  bsn::Transport& side_b();
  // Delivers every packet due at clock.now_ms(), in due-time then insertion order.
  void deliver(const std::function<void(const std::uint8_t*, std::size_t)>& to_a,
               const std::function<void(const std::uint8_t*, std::size_t)>& to_b);
  const LinkStats& stats_a_to_b() const; const LinkStats& stats_b_to_a() const;
};
```
