#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "bsn/event_log.hpp"
#include "bsn/messages.hpp"
#include "bsn/reliable.hpp"

namespace bsn {

/// Data bytes per LOG_CHUNK for a BLE ATT_MTU: min(att_mtu - 15, 502); att_mtu < 23 is treated as 23.
std::size_t log_chunk_data_size(std::uint16_t att_mtu) noexcept;

/// Over UART there is no ATT limit: use the maximum.
inline constexpr std::uint16_t kUartAttMtu = 517;

/// Splits a snapshot of the event log into reliable LOG_CHUNKs, one in flight at a time.
class LogSender {
 public:
  enum class Event : std::uint8_t { None, Completed, Failed };

  /// Snapshots `log` and fixes the chunk size. Returns false if a transfer is active.
  bool start(const EventLog& log, std::uint16_t att_mtu) noexcept;
  bool active() const noexcept { return active_; }
  /// Active and not waiting for an outcome.
  bool has_chunk_to_send() const noexcept { return active_ && !waiting_; }
  /// Precondition: has_chunk_to_send(). The data pointer refers to the internal snapshot.
  Message next_chunk() noexcept;
  /// Outcome of the last chunk sent. Completed after the last chunk is delivered, Failed on failure.
  Event on_outcome(TransferOutcome o) noexcept;
  /// Drops the transfer without an event (e.g. disconnect).
  void abort() noexcept;
  std::uint32_t transfers_completed() const noexcept { return completed_; }
  std::uint32_t transfers_failed() const noexcept { return failed_; }

 private:
  std::array<std::uint8_t, EventLog::kMaxBytes> snapshot_{};
  std::size_t total_ = 0;
  std::size_t chunk_ = 0;
  std::size_t offset_ = 0;    // next byte to send
  std::size_t sent_end_ = 0;  // end offset of the chunk in flight
  bool active_ = false;
  bool waiting_ = false;
  std::uint32_t completed_ = 0;
  std::uint32_t failed_ = 0;
};

/// Reassembles LOG_CHUNKs into a caller-provided buffer.
class LogReceiver {
 public:
  enum class Result : std::uint8_t { Idle, InProgress, Complete, TooLarge, Failed };

  LogReceiver(std::uint8_t* buffer, std::size_t capacity) noexcept;
  /// Call when sending CMD_GET_LOG; result becomes InProgress.
  void begin() noexcept;
  /// Returns the new result when this chunk makes it terminal, otherwise InProgress (or the
  /// current result when Idle or already terminal: such chunks are ignored).
  Result on_chunk(const LogChunk& c) noexcept;
  Result result() const noexcept { return result_; }
  /// Bytes received so far (total when complete).
  std::size_t size() const noexcept { return received_; }

 private:
  std::uint8_t* buffer_;
  std::size_t capacity_;
  Result result_ = Result::Idle;
  std::size_t received_ = 0;
  std::size_t total_ = 0;
  bool have_total_ = false;
};

}  // namespace bsn
