#pragma once

#include <cstddef>
#include <cstdint>

#include "bsn/clock.hpp"
#include "bsn/messages.hpp"
#include "bsn/parser.hpp"
#include "bsn/reliable.hpp"
#include "bsn/transport.hpp"

namespace bsn {

/// Receives each application message exactly once.
class MessageHandler {
 public:
  /// For a reliable frame the returned result goes back in its ACK (and again in the ACK of any
  /// duplicate); it is ignored for TELEMETRY and STATUS. Must not write to the transport.
  virtual AckResult on_message(std::uint8_t seq, const Message& msg) = 0;

 protected:
  ~MessageHandler() = default;
};

struct ReceiverStats {
  std::uint32_t applied = 0;
  std::uint32_t duplicates = 0;
  std::uint32_t nacks_sent = 0;
  std::uint32_t dropped_invalid = 0;
};

/// Parser + sender + receiver over one transport. Fixed memory, no allocation.
/// Not re-entrant: do not call on_bytes() from inside a handler or listener callback.
class Endpoint final : private FrameSink {
 public:
  Endpoint(Transport& transport, const Clock& clock, MessageHandler& handler, SenderListener& listener,
           ReliableConfig cfg = {}) noexcept;

  /// Feeds bytes received from the transport (any piece size).
  void on_bytes(const std::uint8_t* data, std::size_t len) noexcept;
  SendResult send_reliable(const Message& msg) noexcept;
  /// TELEMETRY and STATUS only; fire and forget.
  SendResult send_unreliable(const Message& msg) noexcept;
  void poll() noexcept;
  void link_lost() noexcept;
  /// New connection: aborts the in-flight frame (Failed), clears the parser and the duplicate
  /// state, restarts SEQ at 0.
  void reset() noexcept;

  const ReliableSender& sender() const noexcept { return sender_; }
  const ReceiverStats& receiver_stats() const noexcept { return rx_stats_; }
  const ParserStats& parser_stats() const noexcept { return parser_.stats(); }

 private:
  void on_frame(const FrameView& frame) override;
  void receive_reliable(const FrameView& frame) noexcept;
  void send_control(const Message& msg, std::uint8_t seq) noexcept;

  Transport& transport_;
  MessageHandler& handler_;
  ReliableSender sender_;
  FrameParser parser_;
  ReceiverStats rx_stats_{};
  bool have_last_ = false;
  std::uint8_t last_seq_ = 0;              // last accepted reliable SEQ (valid when have_last_)
  AckResult last_result_ = AckResult::Ok;  // handler result for last_seq_, repeated to duplicates
  std::uint8_t unrel_seq_ = 0;             // rolling SEQ for TELEMETRY / STATUS
};

}  // namespace bsn
