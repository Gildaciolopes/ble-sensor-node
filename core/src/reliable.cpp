#include "bsn/reliable.hpp"

namespace bsn {

bool is_reliable(MsgType t) noexcept {
  switch (t) {
    case MsgType::CmdSetThreshold:
    case MsgType::CmdFan:
    case MsgType::CmdSilenceAlarm:
    case MsgType::CmdGetLog:
    case MsgType::LogChunk:
      return true;
    default:
      return false;
  }
}

ReliableSender::ReliableSender(Transport& transport, const Clock& clock, SenderListener& listener,
                               ReliableConfig cfg) noexcept
    : transport_(transport), clock_(clock), listener_(listener), cfg_(cfg) {}

SendResult ReliableSender::send(const Message& msg) noexcept {
  if (!is_reliable(msg.type)) return SendResult::NotReliable;
  if (state_ == SenderState::WaitAck) return SendResult::Busy;

  const EncodeResult enc = encode_message(msg, next_seq_, frame_.data(), frame_.size());
  if (enc.status != EncodeStatus::Ok) return SendResult::InvalidMessage;

  frame_len_ = enc.size;
  seq_ = next_seq_;
  next_seq_ = static_cast<std::uint8_t>(next_seq_ + 1U);
  retries_ = 0;
  state_ = SenderState::WaitAck;
  ++stats_.sent;
  transmit();
  return SendResult::Ok;
}

void ReliableSender::on_ack(std::uint8_t seq, AckResult result) noexcept {
  if (state_ != SenderState::WaitAck || seq != seq_) return;
  last_result_ = result;
  finish(TransferOutcome::Delivered);
}

void ReliableSender::on_nack(std::uint8_t seq, NackReason /*reason*/) noexcept {
  if (state_ != SenderState::WaitAck || seq != seq_) return;
  ++stats_.nacks;
  retry_or_fail();
}

void ReliableSender::poll() noexcept {
  if (state_ != SenderState::WaitAck || !time_reached(clock_.now_ms(), deadline_)) return;
  ++stats_.timeouts;
  retry_or_fail();
}

void ReliableSender::link_lost() noexcept {
  if (state_ != SenderState::WaitAck) return;
  finish(TransferOutcome::Failed);
}

void ReliableSender::reset() noexcept {
  // Restart SEQ before reporting the abort, so a listener that sends from on_outcome already
  // uses the new connection's sequence.
  next_seq_ = 0;
  link_lost();
}

void ReliableSender::retry_or_fail() noexcept {
  if (retries_ >= cfg_.max_retries) {
    finish(TransferOutcome::Failed);
    return;
  }
  ++retries_;
  ++stats_.retransmissions;
  transmit();
}

void ReliableSender::transmit() noexcept {
  deadline_ = clock_.now_ms() + cfg_.timeout_ms;
  // A refused write is treated like a lost packet: the timeout recovers it.
  static_cast<void>(transport_.write(frame_.data(), frame_len_));
}

void ReliableSender::finish(TransferOutcome outcome) noexcept {
  const std::uint8_t seq = seq_;
  state_ = SenderState::Idle;
  if (outcome == TransferOutcome::Delivered) {
    ++stats_.delivered;
  } else {
    ++stats_.failed;
  }
  listener_.on_outcome(seq, outcome);
}

}  // namespace bsn
