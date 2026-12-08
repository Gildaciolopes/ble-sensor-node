#include "bsn/endpoint.hpp"

#include <array>

namespace bsn {

namespace {
constexpr std::uint8_t kMaxBehind = 127;
}  // namespace

Endpoint::Endpoint(Transport& transport, const Clock& clock, MessageHandler& handler,
                   SenderListener& listener, ReliableConfig cfg) noexcept
    : transport_(transport), handler_(handler), sender_(transport, clock, listener, cfg) {}

void Endpoint::on_bytes(const std::uint8_t* data, std::size_t len) noexcept {
  parser_.feed(data, len, *this);
}

SendResult Endpoint::send_reliable(const Message& msg) noexcept { return sender_.send(msg); }

SendResult Endpoint::send_unreliable(const Message& msg) noexcept {
  if (msg.type != MsgType::Telemetry && msg.type != MsgType::Status) return SendResult::NotReliable;
  std::array<std::uint8_t, kMaxFrameSize> buf{};
  const EncodeResult enc = encode_message(msg, unrel_seq_, buf.data(), buf.size());
  if (enc.status != EncodeStatus::Ok) return SendResult::InvalidMessage;
  unrel_seq_ = static_cast<std::uint8_t>(unrel_seq_ + 1U);
  static_cast<void>(transport_.write(buf.data(), enc.size));
  return SendResult::Ok;
}

void Endpoint::poll() noexcept { sender_.poll(); }

void Endpoint::link_lost() noexcept { sender_.link_lost(); }

void Endpoint::reset() noexcept {
  have_last_ = false;
  last_seq_ = 0;
  unrel_seq_ = 0;
  parser_.reset();
  sender_.reset();
}

void Endpoint::on_frame(const FrameView& frame) {
  const auto type = frame.type;
  if (type == static_cast<std::uint8_t>(MsgType::Ack) || type == static_cast<std::uint8_t>(MsgType::Nack) ||
      type == static_cast<std::uint8_t>(MsgType::Telemetry) ||
      type == static_cast<std::uint8_t>(MsgType::Status)) {
    Message msg{};
    if (decode_message(frame, msg) != PayloadError::Ok) {
      ++rx_stats_.dropped_invalid;
      return;
    }
    switch (msg.type) {
      case MsgType::Ack:
        sender_.on_ack(msg.ack.acked_seq);
        break;
      case MsgType::Nack:
        sender_.on_nack(msg.nack.nacked_seq, msg.nack.reason);
        break;
      default:
        handler_.on_message(frame.seq, msg);
        break;
    }
    return;
  }
  receive_reliable(frame);
}

void Endpoint::receive_reliable(const FrameView& frame) noexcept {
  Message msg{};
  const PayloadError err = decode_message(frame, msg);
  if (err != PayloadError::Ok) {
    ++rx_stats_.nacks_sent;
    send_control(make_nack(frame.seq, to_nack_reason(err)), frame.seq);
    return;
  }

  if (have_last_ && static_cast<std::uint8_t>(last_seq_ - frame.seq) <= kMaxBehind) {
    ++rx_stats_.duplicates;
    send_control(make_ack(frame.seq), frame.seq);
    return;
  }

  // State first, so a handler that re-enters the endpoint sees a consistent receiver.
  have_last_ = true;
  last_seq_ = frame.seq;
  ++rx_stats_.applied;
  send_control(make_ack(frame.seq), frame.seq);
  handler_.on_message(frame.seq, msg);
}

void Endpoint::send_control(const Message& msg, std::uint8_t seq) noexcept {
  std::array<std::uint8_t, kMaxFrameSize> buf{};
  const EncodeResult enc = encode_message(msg, seq, buf.data(), buf.size());
  if (enc.status == EncodeStatus::Ok) static_cast<void>(transport_.write(buf.data(), enc.size));
}

}  // namespace bsn
