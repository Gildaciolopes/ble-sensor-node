// End-to-end reliable transfer over the seeded fault-injection link (spec US3, SC-001, SC-002).
// Device endpoint A sends 4,096 bytes as LOG_CHUNK frames to app endpoint B in simulated time.
#include <gtest/gtest.h>

#include <cstddef>
#include <cstdint>
#include <iostream>
#include <vector>

#include "bsn/endpoint.hpp"
#include "bsn/messages.hpp"
#include "bsn/reliable.hpp"
#include "support/fault_link.hpp"
#include "test_util.hpp"

namespace {

using bsn_test::FakeClock;
using bsn_test::FaultConfig;
using bsn_test::FaultyLink;

constexpr std::uint32_t kPpm = 1'000'000;
constexpr std::uint32_t kExpectedRetransmissions = 42;  // fixed seed, see README

struct Outcomes final : bsn::SenderListener {
  void on_outcome(std::uint8_t /*seq*/, bsn::TransferOutcome outcome) override {
    if (outcome == bsn::TransferOutcome::Delivered) {
      ++delivered;
    } else {
      ++failed;
    }
  }
  std::uint32_t delivered = 0;
  std::uint32_t failed = 0;
};

// Reassembles LOG_CHUNKs and counts how often each chunk is applied.
struct Reassembler final : bsn::MessageHandler {
  explicit Reassembler(std::size_t total, std::size_t chunk)
      : bytes(total, 0), applied(total / chunk, 0), chunk_size(chunk) {}
  bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& msg) override {
    if (msg.type != bsn::MsgType::LogChunk) {
      return bsn::AckResult::Ok;
    }
    const bsn::LogChunk& c = msg.log_chunk;
    for (std::size_t i = 0; i < c.data_len; ++i) {
      bytes[c.offset + i] = c.data[i];
    }
    ++applied[c.offset / chunk_size];
    return bsn::AckResult::Ok;
  }
  std::vector<std::uint8_t> bytes;
  std::vector<std::uint32_t> applied;
  std::size_t chunk_size;
};

struct Ignore final : bsn::MessageHandler {
  bsn::AckResult on_message(std::uint8_t /*seq*/, const bsn::Message& /*msg*/) override {
    return bsn::AckResult::Ok;
  }
};

struct TransferReport {
  bool completed = false;
  std::uint32_t chunks_delivered = 0;
  std::uint32_t chunks_failed = 0;
  bsn::SenderStats sender{};
  bsn::ReceiverStats receiver{};
  bsn_test::LinkStats a_to_b{};
  bsn_test::LinkStats b_to_a{};
  std::uint32_t elapsed_ms = 0;
  std::vector<std::uint8_t> received;
  std::vector<std::uint32_t> applied;
};

TransferReport run_transfer(std::uint64_t seed, std::size_t total, std::size_t chunk, FaultConfig a_to_b,
                            FaultConfig b_to_a, bsn::ReliableConfig cfg) {
  FakeClock clock;
  FaultyLink link(seed, clock, a_to_b, b_to_a);
  Outcomes device_outcomes;
  Outcomes app_outcomes;
  Ignore device_handler;
  Reassembler app_handler(total, chunk);
  bsn::Endpoint device(link.side_a(), clock, device_handler, device_outcomes, cfg);
  bsn::Endpoint app(link.side_b(), clock, app_handler, app_outcomes, cfg);

  std::vector<std::uint8_t> data(total);
  bsn_test::SplitMix64 content(seed ^ 0xC0FFEEULL);
  for (auto& b : data) {
    b = static_cast<std::uint8_t>(content.below(256));
  }

  const std::size_t chunks = total / chunk;
  std::size_t next = 0;
  constexpr std::uint32_t kLimitMs = 10 * 60 * 1000;
  while (clock.now_ms() < kLimitMs) {
    if (device.sender().state() == bsn::SenderState::Idle) {
      if (device_outcomes.failed > 0 || next == chunks) {
        break;
      }
      const auto offset = static_cast<std::uint16_t>(next * chunk);
      const bsn::Message m = bsn::make_log_chunk(static_cast<std::uint16_t>(total), offset,
                                                 data.data() + offset, static_cast<std::uint16_t>(chunk));
      EXPECT_EQ(device.send_reliable(m), bsn::SendResult::Ok);
      ++next;
    }
    clock.advance(1);
    link.deliver([&](const std::uint8_t* p, std::size_t n) { device.on_bytes(p, n); },
                 [&](const std::uint8_t* p, std::size_t n) { app.on_bytes(p, n); });
    device.poll();
    app.poll();
  }

  TransferReport r;
  r.chunks_delivered = device_outcomes.delivered;
  r.chunks_failed = device_outcomes.failed;
  r.completed = device_outcomes.failed == 0 && device_outcomes.delivered == chunks;
  r.sender = device.sender().stats();
  r.receiver = app.receiver_stats();
  r.a_to_b = link.stats_a_to_b();
  r.b_to_a = link.stats_b_to_a();
  r.elapsed_ms = clock.now_ms();
  r.received = app_handler.bytes;
  r.applied = app_handler.applied;
  r.received.resize(total);
  // Compare with the source buffer.
  EXPECT_EQ(r.received, data);
  return r;
}

void print(const char* name, const TransferReport& r) {
  std::cout << "[transfer] " << name << ": chunks=" << r.chunks_delivered << " sent=" << r.sender.sent
            << " retransmissions=" << r.sender.retransmissions << " timeouts=" << r.sender.timeouts
            << " duplicates_at_receiver=" << r.receiver.duplicates
            << " link_a_to_b(dropped=" << r.a_to_b.dropped << "/" << r.a_to_b.sent
            << ") link_b_to_a(dropped=" << r.b_to_a.dropped << "/" << r.b_to_a.sent
            << ") simulated_ms=" << r.elapsed_ms << "\n";
}

void expect_each_chunk_applied_once(const TransferReport& r) {
  for (std::size_t i = 0; i < r.applied.size(); ++i) {
    EXPECT_EQ(r.applied[i], 1U) << "chunk " << i;
  }
}

TEST(Transfer, FourKilobytesSurviveThirtyPercentLossBothWays) {
  FaultConfig lossy;
  lossy.drop_ppm = 30 * kPpm / 100;
  lossy.delay_ms = 10;
  bsn::ReliableConfig cfg;
  cfg.timeout_ms = 100;
  cfg.max_retries = 12;

  const TransferReport r = run_transfer(0x0002'4B00'0030ULL, 4096, 128, lossy, lossy, cfg);
  print("4096 B, 32 x 128 B chunks, 30% drop each way", r);

  ASSERT_TRUE(r.completed);
  EXPECT_EQ(r.chunks_delivered, 32U);
  expect_each_chunk_applied_once(r);
  EXPECT_EQ(r.sender.sent, 32U);
  // Fixed seed: the exact count is part of the documented result (README, docs/protocol.md).
  EXPECT_EQ(r.sender.retransmissions, kExpectedRetransmissions);
  // Other figures quoted in docs/protocol.md for this seed.
  EXPECT_EQ(r.a_to_b.dropped, 26U);
  EXPECT_EQ(r.a_to_b.sent, 74U);
  EXPECT_EQ(r.b_to_a.dropped, 16U);
  EXPECT_EQ(r.b_to_a.sent, 48U);
  EXPECT_EQ(r.elapsed_ms, 4840U);
  RecordProperty("retransmissions", static_cast<int>(r.sender.retransmissions));
}

TEST(Transfer, SurvivesDropDuplicateReorderAndCorruption) {
  FaultConfig bad;
  bad.drop_ppm = 10 * kPpm / 100;
  bad.duplicate_ppm = 10 * kPpm / 100;
  bad.reorder_ppm = 10 * kPpm / 100;
  bad.corrupt_ppm = 5 * kPpm / 100;
  bad.delay_ms = 10;
  bsn::ReliableConfig cfg;
  cfg.timeout_ms = 100;
  cfg.max_retries = 12;

  for (std::uint64_t seed = 1; seed <= 5; ++seed) {
    const TransferReport r = run_transfer(seed, 4096, 128, bad, bad, cfg);
    print("4096 B, mixed faults", r);
    ASSERT_TRUE(r.completed) << "seed " << seed;
    expect_each_chunk_applied_once(r);
    EXPECT_GT(r.a_to_b.duplicated + r.b_to_a.duplicated, 0U);
    EXPECT_GT(r.a_to_b.corrupted + r.b_to_a.corrupted, 0U);
  }
}

TEST(Transfer, SequenceWrapsDuringLongTransfer) {
  FaultConfig lossy;
  lossy.drop_ppm = 20 * kPpm / 100;
  lossy.delay_ms = 5;
  bsn::ReliableConfig cfg;
  cfg.timeout_ms = 50;
  cfg.max_retries = 12;

  // 300 chunks of 32 B: SEQ goes past 255 and wraps to 0.
  const TransferReport r = run_transfer(7, 300 * 32, 32, lossy, lossy, cfg);
  print("9600 B, 300 x 32 B chunks, 20% drop each way", r);
  ASSERT_TRUE(r.completed);
  expect_each_chunk_applied_once(r);
}

TEST(Transfer, SameSeedSameResult) {
  FaultConfig lossy;
  lossy.drop_ppm = 30 * kPpm / 100;
  bsn::ReliableConfig cfg;
  cfg.timeout_ms = 100;
  cfg.max_retries = 12;
  const TransferReport a = run_transfer(42, 2048, 128, lossy, lossy, cfg);
  const TransferReport b = run_transfer(42, 2048, 128, lossy, lossy, cfg);
  EXPECT_EQ(a.sender.retransmissions, b.sender.retransmissions);
  EXPECT_EQ(a.elapsed_ms, b.elapsed_ms);
  EXPECT_EQ(a.receiver.duplicates, b.receiver.duplicates);
}

}  // namespace
