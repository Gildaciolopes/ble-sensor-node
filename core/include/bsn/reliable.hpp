#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "bsn/clock.hpp"
#include "bsn/messages.hpp"
#include "bsn/protocol.hpp"
#include "bsn/transport.hpp"

namespace bsn {

struct ReliableConfig {
  std::uint32_t timeout_ms = 500;
  std::uint8_t max_retries = 5;  // attempts = 1 + max_retries
};

enum class SendResult : std::uint8_t { Ok, Busy, NotReliable, InvalidMessage };
enum class TransferOutcome : std::uint8_t { Delivered, Failed };
enum class SenderState : std::uint8_t { Idle, WaitAck };

/// True for the frames that must be acknowledged: CMD_* and LOG_CHUNK.
bool is_reliable(MsgType t) noexcept;

/// Receives the outcome of every reliable frame, exactly once. The sender's state is already
/// updated when this is called, so the listener may send the next frame from inside it.
class SenderListener {
 public:
  virtual void on_outcome(std::uint8_t seq, TransferOutcome outcome) = 0;

 protected:
  ~SenderListener() = default;
};

struct SenderStats {
  std::uint32_t sent = 0;
  std::uint32_t retransmissions = 0;
  std::uint32_t timeouts = 0;
  std::uint32_t nacks = 0;
  std::uint32_t delivered = 0;
  std::uint32_t failed = 0;
};

/// Stop-and-wait sender: one reliable frame in flight. Fixed memory, no allocation.
class ReliableSender {
 public:
  ReliableSender(Transport& transport, const Clock& clock, SenderListener& listener,
                 ReliableConfig cfg = {}) noexcept;

  /// Encodes `msg` with the next SEQ, writes it and starts the timer.
  SendResult send(const Message& msg) noexcept;
  /// Ignored unless `seq` is the frame in flight. `result` is kept for last_result().
  void on_ack(std::uint8_t seq, AckResult result = AckResult::Ok) noexcept;
  /// In flight: immediate retransmission, counted as a retry (or Failed when none are left).
  void on_nack(std::uint8_t seq, NackReason reason) noexcept;
  /// Call regularly: on timeout retransmits or reports Failed.
  void poll() noexcept;
  /// In flight: reports Failed at once.
  void link_lost() noexcept;
  /// link_lost() and restart SEQ at 0.
  void reset() noexcept;

  SenderState state() const noexcept { return state_; }
  std::uint8_t next_seq() const noexcept { return next_seq_; }
  const SenderStats& stats() const noexcept { return stats_; }
  /// Result carried by the ACK that delivered the latest frame; read it in on_outcome(Delivered).
  AckResult last_result() const noexcept { return last_result_; }

 private:
  void retry_or_fail() noexcept;
  void transmit() noexcept;
  void finish(TransferOutcome outcome) noexcept;

  Transport& transport_;
  const Clock& clock_;
  SenderListener& listener_;
  ReliableConfig cfg_;

  std::array<std::uint8_t, kMaxFrameSize> frame_{};
  std::size_t frame_len_ = 0;
  SenderState state_ = SenderState::Idle;
  std::uint8_t seq_ = 0;  // SEQ of the frame in flight
  std::uint8_t next_seq_ = 0;
  std::uint8_t retries_ = 0;
  std::uint32_t deadline_ = 0;
  AckResult last_result_ = AckResult::Ok;
  SenderStats stats_{};
};

}  // namespace bsn
