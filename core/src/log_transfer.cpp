#include "bsn/log_transfer.hpp"

#include <algorithm>

namespace bsn {

std::size_t log_chunk_data_size(std::uint16_t att_mtu) noexcept {
  const std::size_t mtu = att_mtu < 23 ? std::size_t{23} : std::size_t{att_mtu};
  return std::min<std::size_t>(mtu - 15U, 502U);
}

bool LogSender::start(const EventLog& log, std::uint16_t att_mtu) noexcept {
  if (active_) {
    return false;
  }
  total_ = log.serialize(snapshot_.data(), snapshot_.size());
  chunk_ = log_chunk_data_size(att_mtu);
  offset_ = 0;
  sent_end_ = 0;
  waiting_ = false;
  active_ = true;
  return true;
}

Message LogSender::next_chunk() noexcept {
  const std::size_t n = std::min(chunk_, total_ - offset_);
  const Message m =
      make_log_chunk(static_cast<std::uint16_t>(total_), static_cast<std::uint16_t>(offset_),
                     total_ == 0 ? nullptr : snapshot_.data() + offset_, static_cast<std::uint16_t>(n));
  sent_end_ = offset_ + n;
  waiting_ = true;
  return m;
}

LogSender::Event LogSender::on_outcome(TransferOutcome o) noexcept {
  if (!active_ || !waiting_) {
    return Event::None;
  }
  waiting_ = false;
  if (o == TransferOutcome::Failed) {
    active_ = false;
    ++failed_;
    return Event::Failed;
  }
  offset_ = sent_end_;
  // An empty log sends one zero-length chunk: offset_ == 0 == total_ afterwards.
  if (offset_ >= total_) {
    active_ = false;
    ++completed_;
    return Event::Completed;
  }
  return Event::None;
}

void LogSender::abort() noexcept {
  active_ = false;
  waiting_ = false;
}

LogReceiver::LogReceiver(std::uint8_t* buffer, std::size_t capacity) noexcept
    : buffer_(buffer), capacity_(capacity) {}

void LogReceiver::begin() noexcept {
  result_ = Result::InProgress;
  received_ = 0;
  total_ = 0;
  have_total_ = false;
}

LogReceiver::Result LogReceiver::on_chunk(const LogChunk& c) noexcept {
  if (result_ != Result::InProgress) {
    return result_;
  }
  if (!have_total_) {
    if (c.offset != 0) {
      result_ = Result::Failed;
      return result_;
    }
    if (c.total_len > capacity_) {
      result_ = Result::TooLarge;
      return result_;
    }
    total_ = c.total_len;
    have_total_ = true;
  } else if (c.total_len != total_ || c.offset != received_) {
    result_ = Result::Failed;
    return result_;
  }
  if (c.data_len > total_ - received_ || (c.data_len > 0 && c.data == nullptr)) {
    result_ = Result::Failed;
    return result_;
  }
  for (std::size_t i = 0; i < c.data_len; ++i) {
    buffer_[received_ + i] = c.data[i];
  }
  received_ += c.data_len;
  if (received_ == total_) {
    result_ = Result::Complete;
  }
  return result_;
}

}  // namespace bsn
