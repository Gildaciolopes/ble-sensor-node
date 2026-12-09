// Log transfer: chunk sizing, LogSender, LogReceiver and end-to-end over the fault link
// (spec 003 US2, FR-005..FR-008, SC-002).
#include "bsn/log_transfer.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "bsn/endpoint.hpp"
#include "bsn/event_log.hpp"
#include "bsn/messages.hpp"
#include "bsn/reliable.hpp"
#include "support/fault_link.hpp"
#include "test_util.hpp"

namespace {

using bsn::EventLog;
using bsn::LogReceiver;
using bsn::LogSender;
using bsn::TransferOutcome;
using bsn_test::FakeClock;
using bsn_test::FaultConfig;
using bsn_test::FaultyLink;
using Result = LogReceiver::Result;
using Event = LogSender::Event;

constexpr std::uint32_t kPpm = 1'000'000;

void fill_log(EventLog& log, std::size_t records, std::uint32_t salt = 0) {
  for (std::size_t i = 0; i < records; ++i) {
    const auto n = static_cast<std::uint32_t>(i) + salt;
    log.append(bsn::LogRecord{n * 7U + 1U, static_cast<bsn::SensorState>(n % 5U),
                              static_cast<bsn::SensorState>((n + 1U) % 5U),
                              static_cast<std::uint16_t>(100U + n * 13U)});
  }
}

std::vector<std::uint8_t> serialized(const EventLog& log) {
  std::vector<std::uint8_t> bytes(EventLog::kMaxBytes);
  bytes.resize(log.serialize(bytes.data(), bytes.size()));
  return bytes;
}

// ---------------------------------------------------------------- chunk size

TEST(LogChunkSize, MatchesRule) {
  EXPECT_EQ(bsn::log_chunk_data_size(20), 8U);  // below 23 is treated as 23
  EXPECT_EQ(bsn::log_chunk_data_size(23), 8U);
  EXPECT_EQ(bsn::log_chunk_data_size(185), 170U);
  EXPECT_EQ(bsn::log_chunk_data_size(247), 232U);
  EXPECT_EQ(bsn::log_chunk_data_size(517), 502U);
  EXPECT_EQ(bsn::log_chunk_data_size(65535), 502U);
  EXPECT_EQ(bsn::log_chunk_data_size(bsn::kUartAttMtu), 502U);
}

// ---------------------------------------------------------------- sender

// Drives a sender to completion with every chunk delivered; returns the chunk data sizes.
std::vector<std::size_t> run_sender(LogSender& s, std::vector<std::uint8_t>& bytes, std::uint16_t& total) {
  std::vector<std::size_t> sizes;
  Event last = Event::None;
  while (s.has_chunk_to_send()) {
    const bsn::Message m = s.next_chunk();
    EXPECT_EQ(m.type, bsn::MsgType::LogChunk);
    EXPECT_FALSE(s.has_chunk_to_send());
    total = m.log_chunk.total_len;
    EXPECT_EQ(m.log_chunk.offset, bytes.size());
    for (std::size_t i = 0; i < m.log_chunk.data_len; ++i) {
      bytes.push_back(m.log_chunk.data[i]);
    }
    sizes.push_back(m.log_chunk.data_len);
    last = s.on_outcome(TransferOutcome::Delivered);
  }
  EXPECT_EQ(last, Event::Completed);
  EXPECT_FALSE(s.active());
  return sizes;
}

TEST(LogSender, SplitsIntoMtuSizedChunks) {
  EventLog log;
  fill_log(log, 64);
  LogSender s;
  ASSERT_TRUE(s.start(log, 23));
  std::vector<std::uint8_t> bytes;
  std::uint16_t total = 0;
  const std::vector<std::size_t> sizes = run_sender(s, bytes, total);
  EXPECT_EQ(sizes.size(), 64U);  // 512 / 8: exact multiple, no short last chunk
  EXPECT_TRUE(std::all_of(sizes.begin(), sizes.end(), [](std::size_t n) { return n == 8; }));
  EXPECT_EQ(total, 512U);
  EXPECT_EQ(bytes, serialized(log));
  EXPECT_EQ(s.transfers_completed(), 1U);
  EXPECT_EQ(s.transfers_failed(), 0U);
}

TEST(LogSender, ShortLastChunk) {
  EventLog log;
  fill_log(log, 64);
  LogSender s;
  ASSERT_TRUE(s.start(log, 185));  // 170 B chunks: 170, 170, 170, 2
  std::vector<std::uint8_t> bytes;
  std::uint16_t total = 0;
  const std::vector<std::size_t> sizes = run_sender(s, bytes, total);
  EXPECT_EQ(sizes, (std::vector<std::size_t>{170, 170, 170, 2}));
  EXPECT_EQ(bytes, serialized(log));
}

TEST(LogSender, OneRecordIsOneChunk) {
  EventLog log;
  fill_log(log, 1);
  LogSender s;
  ASSERT_TRUE(s.start(log, 517));
  std::vector<std::uint8_t> bytes;
  std::uint16_t total = 0;
  EXPECT_EQ(run_sender(s, bytes, total), (std::vector<std::size_t>{8}));
  EXPECT_EQ(total, 8U);
  EXPECT_EQ(bytes, serialized(log));
}

TEST(LogSender, EmptyLogIsExactlyOneEmptyChunk) {
  EventLog log;
  LogSender s;
  ASSERT_TRUE(s.start(log, 185));
  ASSERT_TRUE(s.has_chunk_to_send());
  const bsn::Message m = s.next_chunk();
  EXPECT_EQ(m.log_chunk.total_len, 0U);
  EXPECT_EQ(m.log_chunk.offset, 0U);
  EXPECT_EQ(m.log_chunk.data_len, 0U);
  EXPECT_EQ(s.on_outcome(TransferOutcome::Delivered), Event::Completed);
  EXPECT_FALSE(s.active());
  EXPECT_FALSE(s.has_chunk_to_send());
  EXPECT_EQ(s.transfers_completed(), 1U);
}

TEST(LogSender, StartRefusedWhileActive) {
  EventLog log;
  fill_log(log, 4);
  LogSender s;
  EXPECT_FALSE(s.active());
  EXPECT_FALSE(s.has_chunk_to_send());
  ASSERT_TRUE(s.start(log, 23));
  EXPECT_TRUE(s.active());
  EXPECT_FALSE(s.start(log, 23));
}

TEST(LogSender, FailureReportedOnceAndSenderInactive) {
  EventLog log;
  fill_log(log, 4);
  LogSender s;
  ASSERT_TRUE(s.start(log, 23));
  (void)s.next_chunk();
  EXPECT_EQ(s.on_outcome(TransferOutcome::Delivered), Event::None);
  (void)s.next_chunk();
  EXPECT_EQ(s.on_outcome(TransferOutcome::Failed), Event::Failed);
  EXPECT_FALSE(s.active());
  EXPECT_FALSE(s.has_chunk_to_send());
  EXPECT_EQ(s.on_outcome(TransferOutcome::Failed), Event::None);  // not reported twice
  EXPECT_EQ(s.transfers_failed(), 1U);
  EXPECT_EQ(s.transfers_completed(), 0U);
  EXPECT_TRUE(s.start(log, 23));  // a new transfer can start
}

TEST(LogSender, AbortEndsWithoutEvent) {
  EventLog log;
  fill_log(log, 4);
  LogSender s;
  ASSERT_TRUE(s.start(log, 23));
  (void)s.next_chunk();
  s.abort();
  EXPECT_FALSE(s.active());
  EXPECT_EQ(s.on_outcome(TransferOutcome::Failed), Event::None);
  EXPECT_EQ(s.transfers_failed(), 0U);
  EXPECT_EQ(s.transfers_completed(), 0U);
}

TEST(LogSender, SnapshotIgnoresLaterAppends) {
  EventLog log;
  fill_log(log, 64);
  const std::vector<std::uint8_t> before = serialized(log);
  LogSender s;
  ASSERT_TRUE(s.start(log, 185));
  fill_log(log, 10, 1000);  // overwrites the oldest records after the snapshot
  ASSERT_NE(serialized(log), before);
  std::vector<std::uint8_t> bytes;
  std::uint16_t total = 0;
  (void)run_sender(s, bytes, total);
  EXPECT_EQ(bytes, before);
}

TEST(LogSender, ChunkSizeFixedForTheTransfer) {
  EventLog log;
  fill_log(log, 64);
  LogSender s;
  ASSERT_TRUE(s.start(log, 23));
  EXPECT_EQ(s.next_chunk().log_chunk.data_len, 8U);
  EXPECT_EQ(s.on_outcome(TransferOutcome::Delivered), Event::None);
  EXPECT_EQ(s.next_chunk().log_chunk.data_len, 8U);  // no way to change it mid-transfer
}

// ---------------------------------------------------------------- receiver

bsn::LogChunk chunk(std::uint16_t total, std::uint16_t offset, const std::vector<std::uint8_t>& d,
                    std::size_t from, std::size_t n) {
  return bsn::LogChunk{total, offset, n == 0 ? nullptr : d.data() + from, static_cast<std::uint16_t>(n)};
}

TEST(LogReceiver, IdleIgnoresChunks) {
  std::array<std::uint8_t, 16> buf{};
  LogReceiver r(buf.data(), buf.size());
  EXPECT_EQ(r.result(), Result::Idle);
  const std::vector<std::uint8_t> d(8, 0xAA);
  EXPECT_EQ(r.on_chunk(chunk(8, 0, d, 0, 8)), Result::Idle);
  EXPECT_EQ(r.result(), Result::Idle);
  EXPECT_EQ(r.size(), 0U);
}

TEST(LogReceiver, CompletesInOrder) {
  std::array<std::uint8_t, 16> buf{};
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  EXPECT_EQ(r.result(), Result::InProgress);
  std::vector<std::uint8_t> d(12);
  for (std::size_t i = 0; i < d.size(); ++i) {
    d[i] = static_cast<std::uint8_t>(i + 1);
  }
  EXPECT_EQ(r.on_chunk(chunk(12, 0, d, 0, 8)), Result::InProgress);
  EXPECT_EQ(r.size(), 8U);
  EXPECT_EQ(r.on_chunk(chunk(12, 8, d, 8, 4)), Result::Complete);
  EXPECT_EQ(r.size(), 12U);
  EXPECT_TRUE(std::equal(d.begin(), d.end(), buf.begin()));
}

TEST(LogReceiver, EmptyLogCompletesOnFirstChunk) {
  std::array<std::uint8_t, 16> buf{};
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  const std::vector<std::uint8_t> none;
  EXPECT_EQ(r.on_chunk(chunk(0, 0, none, 0, 0)), Result::Complete);
  EXPECT_EQ(r.size(), 0U);
}

TEST(LogReceiver, TooLargeIgnoresTheRestOfTheTransfer) {
  std::array<std::uint8_t, 16> buf{};
  buf.fill(0x55);
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  const std::vector<std::uint8_t> d(17, 0xAA);
  EXPECT_EQ(r.on_chunk(chunk(17, 0, d, 0, 8)), Result::TooLarge);
  EXPECT_EQ(r.on_chunk(chunk(17, 8, d, 8, 8)), Result::TooLarge);
  EXPECT_EQ(r.result(), Result::TooLarge);
  EXPECT_EQ(buf[0], 0x55);  // nothing written
}

TEST(LogReceiver, FirstChunkMustStartAtOffsetZero) {
  std::array<std::uint8_t, 16> buf{};
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  const std::vector<std::uint8_t> d(16, 1);
  EXPECT_EQ(r.on_chunk(chunk(16, 8, d, 8, 8)), Result::Failed);
}

TEST(LogReceiver, OutOfOrderOffsetFails) {
  std::array<std::uint8_t, 32> buf{};
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  const std::vector<std::uint8_t> d(24, 1);
  EXPECT_EQ(r.on_chunk(chunk(24, 0, d, 0, 8)), Result::InProgress);
  EXPECT_EQ(r.on_chunk(chunk(24, 16, d, 16, 8)), Result::Failed);  // skipped 8..15
}

TEST(LogReceiver, RepeatedOffsetFails) {
  std::array<std::uint8_t, 32> buf{};
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  const std::vector<std::uint8_t> d(24, 1);
  EXPECT_EQ(r.on_chunk(chunk(24, 0, d, 0, 8)), Result::InProgress);
  EXPECT_EQ(r.on_chunk(chunk(24, 0, d, 0, 8)), Result::Failed);
}

TEST(LogReceiver, TotalLenMismatchFails) {
  std::array<std::uint8_t, 32> buf{};
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  const std::vector<std::uint8_t> d(24, 1);
  EXPECT_EQ(r.on_chunk(chunk(24, 0, d, 0, 8)), Result::InProgress);
  EXPECT_EQ(r.on_chunk(chunk(20, 8, d, 8, 8)), Result::Failed);
}

TEST(LogReceiver, ChunkPastTotalFails) {
  std::array<std::uint8_t, 32> buf{};
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  const std::vector<std::uint8_t> d(24, 1);
  EXPECT_EQ(r.on_chunk(chunk(10, 0, d, 0, 8)), Result::InProgress);
  EXPECT_EQ(r.on_chunk(chunk(10, 8, d, 8, 8)), Result::Failed);  // 16 > 10
}

TEST(LogReceiver, ChunksAfterTerminalResultAreIgnored) {
  std::array<std::uint8_t, 16> buf{};
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  const std::vector<std::uint8_t> d(8, 0x42);
  EXPECT_EQ(r.on_chunk(chunk(8, 0, d, 0, 8)), Result::Complete);
  const std::vector<std::uint8_t> other(8, 0x99);
  EXPECT_EQ(r.on_chunk(chunk(8, 0, other, 0, 8)), Result::Complete);
  EXPECT_EQ(buf[0], 0x42);
  EXPECT_EQ(r.size(), 8U);

  r.begin();
  EXPECT_EQ(r.on_chunk(chunk(16, 8, d, 0, 8)), Result::Failed);
  EXPECT_EQ(r.on_chunk(chunk(8, 0, d, 0, 8)), Result::Failed);  // stays failed
}

TEST(LogReceiver, BeginRestarts) {
  std::array<std::uint8_t, 16> buf{};
  LogReceiver r(buf.data(), buf.size());
  r.begin();
  const std::vector<std::uint8_t> d(16, 7);
  EXPECT_EQ(r.on_chunk(chunk(16, 0, d, 0, 8)), Result::InProgress);
  r.begin();
  EXPECT_EQ(r.result(), Result::InProgress);
  EXPECT_EQ(r.size(), 0U);
  EXPECT_EQ(r.on_chunk(chunk(8, 0, d, 0, 8)), Result::Complete);  // different total_len is fine now
}

// ---------------------------------------------------------------- end to end

// Records every frame the device writes.
class RecordingTransport final : public bsn::Transport {
 public:
  explicit RecordingTransport(bsn::Transport& inner) : inner_(inner) {}
  bool write(const std::uint8_t* data, std::size_t len) noexcept override {
    max_len = std::max(max_len, len);
    ++writes;
    return inner_.write(data, len);
  }
  std::size_t max_len = 0;
  std::size_t writes = 0;

 private:
  bsn::Transport& inner_;
};

// Device-side glue: forwards outcomes of LOG_CHUNK frames (the only reliable frames sent here).
struct DeviceGlue final : bsn::SenderListener {
  explicit DeviceGlue(LogSender& s) : sender(s) {}
  void on_outcome(std::uint8_t /*seq*/, TransferOutcome o) override {
    const Event e = sender.on_outcome(o);
    if (e == Event::Completed) {
      ++completed_events;
    } else if (e == Event::Failed) {
      ++failed_events;
    }
  }
  LogSender& sender;
  std::uint32_t completed_events = 0;
  std::uint32_t failed_events = 0;
};

// App-side: feeds chunks to the receiver and counts them.
struct AppHandler final : bsn::MessageHandler {
  explicit AppHandler(LogReceiver& r) : receiver(r) {}
  bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& msg) override {
    if (msg.type == bsn::MsgType::LogChunk) {
      ++chunks;
      (void)receiver.on_chunk(msg.log_chunk);
    }
    return bsn::AckResult::Ok;
  }
  LogReceiver& receiver;
  std::uint32_t chunks = 0;
};

struct Ignore final : bsn::MessageHandler {
  bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& /*msg*/) override {
    return bsn::AckResult::Ok;
  }
};

struct E2e {
  Result result = Result::Idle;
  std::vector<std::uint8_t> received;
  std::size_t max_frame = 0;
  std::uint32_t chunks = 0;
  std::uint32_t completed_events = 0;
  std::uint32_t failed_events = 0;
  std::uint32_t transfers_completed = 0;
  std::uint32_t transfers_failed = 0;
  bool sender_active = false;
};

template <typename Mutate>
E2e run_e2e(std::uint64_t seed, std::uint16_t mtu, std::uint32_t drop_ppm, EventLog& log, Mutate mutate) {
  FakeClock clock;
  FaultConfig lossy;
  lossy.drop_ppm = drop_ppm;
  lossy.delay_ms = 10;
  FaultyLink link(seed, clock, lossy, lossy);
  RecordingTransport device_tx(link.side_a());
  bsn::ReliableConfig cfg;
  cfg.timeout_ms = 100;
  cfg.max_retries = 12;
  if (drop_ppm == kPpm) {
    cfg.max_retries = 2;
  }

  LogSender sender;
  DeviceGlue glue(sender);
  Ignore device_handler;
  std::array<std::uint8_t, EventLog::kMaxBytes> buffer{};
  LogReceiver receiver(buffer.data(), buffer.size());
  AppHandler app_handler(receiver);
  struct NoOutcome final : bsn::SenderListener {
    void on_outcome(std::uint8_t /*seq*/, TransferOutcome /*o*/) override {}
  } app_listener;
  bsn::Endpoint device(device_tx, clock, device_handler, glue, cfg);
  bsn::Endpoint app(link.side_b(), clock, app_handler, app_listener, cfg);

  receiver.begin();
  EXPECT_TRUE(sender.start(log, mtu));
  mutate(log);  // after the snapshot

  constexpr std::uint32_t kLimitMs = 10 * 60 * 1000;
  while (clock.now_ms() < kLimitMs) {
    if (sender.has_chunk_to_send() && device.sender().state() == bsn::SenderState::Idle) {
      EXPECT_EQ(device.send_reliable(sender.next_chunk()), bsn::SendResult::Ok);
    }
    if (!sender.active() && device.sender().state() == bsn::SenderState::Idle) {
      break;
    }
    clock.advance(1);
    link.deliver([&](const std::uint8_t* p, std::size_t n) { device.on_bytes(p, n); },
                 [&](const std::uint8_t* p, std::size_t n) { app.on_bytes(p, n); });
    device.poll();
    app.poll();
  }

  E2e r;
  r.result = receiver.result();
  r.received.assign(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(receiver.size()));
  r.max_frame = device_tx.max_len;
  r.chunks = app_handler.chunks;
  r.completed_events = glue.completed_events;
  r.failed_events = glue.failed_events;
  r.transfers_completed = sender.transfers_completed();
  r.transfers_failed = sender.transfers_failed();
  r.sender_active = sender.active();
  return r;
}

std::size_t ceil_div(std::size_t a, std::size_t b) { return (a + b - 1) / b; }

TEST(LogTransferE2E, FullLogReassembledAtEachMtuOverLossyLink) {
  for (const std::uint16_t mtu : {std::uint16_t{23}, std::uint16_t{185}, std::uint16_t{517}}) {
    EventLog log;
    fill_log(log, 64);
    ASSERT_EQ(log.size() * EventLog::kRecordSize, 512U);
    const std::vector<std::uint8_t> expected = serialized(log);

    const E2e r = run_e2e(0xB5A0ULL + mtu, mtu, 20 * kPpm / 100, log, [](EventLog&) {});

    EXPECT_EQ(r.result, Result::Complete) << "mtu " << mtu;
    EXPECT_EQ(r.received, expected) << "mtu " << mtu;
    EXPECT_LE(r.max_frame, static_cast<std::size_t>(mtu) - 3U) << "mtu " << mtu;
    EXPECT_EQ(r.chunks, ceil_div(512, bsn::log_chunk_data_size(mtu))) << "mtu " << mtu;
    EXPECT_EQ(r.completed_events, 1U) << "mtu " << mtu;
    EXPECT_EQ(r.failed_events, 0U) << "mtu " << mtu;
    EXPECT_EQ(r.transfers_completed, 1U) << "mtu " << mtu;
    EXPECT_FALSE(r.sender_active) << "mtu " << mtu;
  }
}

TEST(LogTransferE2E, EmptyLogOverLossyLink) {
  EventLog log;
  const E2e r = run_e2e(11, 185, 20 * kPpm / 100, log, [](EventLog&) {});
  EXPECT_EQ(r.result, Result::Complete);
  EXPECT_TRUE(r.received.empty());
  EXPECT_EQ(r.chunks, 1U);
  EXPECT_EQ(r.completed_events, 1U);
}

TEST(LogTransferE2E, SnapshotIsolatedFromAppendsDuringTransfer) {
  EventLog log;
  fill_log(log, 64);
  const std::vector<std::uint8_t> at_start = serialized(log);
  const E2e r = run_e2e(21, 23, 20 * kPpm / 100, log, [](EventLog& l) { fill_log(l, 20, 5000); });
  ASSERT_NE(serialized(log), at_start);
  EXPECT_EQ(r.result, Result::Complete);
  EXPECT_EQ(r.received, at_start);
}

TEST(LogTransferE2E, TotalLossFailsOnceAndReceiverStaysInProgress) {
  EventLog log;
  fill_log(log, 64);
  const E2e r = run_e2e(31, 185, kPpm, log, [](EventLog&) {});
  EXPECT_EQ(r.failed_events, 1U);
  EXPECT_EQ(r.transfers_failed, 1U);
  EXPECT_EQ(r.transfers_completed, 0U);
  EXPECT_FALSE(r.sender_active);
  EXPECT_EQ(r.result, Result::InProgress);
  EXPECT_EQ(r.chunks, 0U);
}

}  // namespace
