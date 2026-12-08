#include "bsn/parser.hpp"

#include <cstring>

namespace bsn {

void FrameParser::drop(std::size_t n, bool count_discarded) noexcept {
  if (n > fill_) {
    n = fill_;
  }
  if (count_discarded) {
    stats_.bytes_discarded += static_cast<std::uint32_t>(n);
  }
  fill_ -= n;
  if (fill_ > 0 && n > 0) {
    std::memmove(buf_.data(), buf_.data() + n, fill_);
  }
}

void FrameParser::process(FrameSink& sink) noexcept {
  while (fill_ > 0) {
    if (buf_[0] != kSof) {
      std::size_t skip = 1;
      while (skip < fill_ && buf_[skip] != kSof) {
        ++skip;
      }
      drop(skip, true);
      continue;
    }
    if (fill_ >= 2 && buf_[1] != kVersion) {
      ++stats_.bad_version;
      sink.on_reject(RejectReason::BadVersion);
      drop(1, true);
      continue;
    }
    if (fill_ < kHeaderSize) {
      return;
    }
    const std::size_t payload_len =
        static_cast<std::size_t>(buf_[4]) | (static_cast<std::size_t>(buf_[5]) << 8U);
    if (payload_len > kMaxPayload) {
      ++stats_.bad_length;
      sink.on_reject(RejectReason::BadLength);
      drop(1, true);
      continue;
    }
    const std::size_t total = kFrameOverhead + payload_len;
    if (fill_ < total) {
      return;
    }
    FrameView view{};
    if (decode_frame(buf_.data(), total, view) == DecodeStatus::Ok) {
      ++stats_.frames;
      sink.on_frame(view);
      drop(total, false);
    } else {
      ++stats_.bad_crc;
      sink.on_reject(RejectReason::BadCrc);
      drop(1, true);
    }
  }
}

void FrameParser::feed(const std::uint8_t* data, std::size_t len, FrameSink& sink) noexcept {
  for (std::size_t i = 0; i < len; ++i) {
    // A full buffer always holds a complete candidate, which process() consumes or rejects,
    // so there is room for one more byte here.
    buf_[fill_++] = data[i];
    process(sink);
  }
}

void FrameParser::reset() noexcept { fill_ = 0; }

}  // namespace bsn
