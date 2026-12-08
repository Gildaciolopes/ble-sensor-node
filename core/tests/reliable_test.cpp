#include "bsn/reliable.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "bsn/messages.hpp"

namespace {

using Bytes = std::vector<std::uint8_t>;

class TestClock final : public bsn::Clock {
 public:
  std::uint32_t now_ms() const noexcept override { return now; }
  std::uint32_t now = 0;
};

class RecordingTransport final : public bsn::Transport {
 public:
  bool write(const std::uint8_t* data, std::size_t len) noexcept override {
    writes.emplace_back(data, data + len);
    return accept;
  }
  std::vector<Bytes> writes;
  bool accept = true;
};

class RecordingListener final : public bsn::SenderListener {
 public:
  void on_outcome(std::uint8_t seq, bsn::TransferOutcome outcome) override {
    outcomes.emplace_back(seq, outcome);
  }
  std::vector<std::pair<std::uint8_t, bsn::TransferOutcome>> outcomes;
};

struct Fixture {
  explicit Fixture(bsn::ReliableConfig cfg = {}) : sender(transport, clock, listener, cfg) {}
  TestClock clock;
  RecordingTransport transport;
  RecordingListener listener;
  bsn::ReliableSender sender;
};

TEST(ReliableSender, IsReliableTypes) {
  EXPECT_TRUE(bsn::is_reliable(bsn::MsgType::CmdSetThreshold));
  EXPECT_TRUE(bsn::is_reliable(bsn::MsgType::CmdFan));
  EXPECT_TRUE(bsn::is_reliable(bsn::MsgType::CmdSilenceAlarm));
  EXPECT_TRUE(bsn::is_reliable(bsn::MsgType::CmdGetLog));
  EXPECT_TRUE(bsn::is_reliable(bsn::MsgType::LogChunk));
  EXPECT_FALSE(bsn::is_reliable(bsn::MsgType::Telemetry));
  EXPECT_FALSE(bsn::is_reliable(bsn::MsgType::Status));
  EXPECT_FALSE(bsn::is_reliable(bsn::MsgType::Ack));
  EXPECT_FALSE(bsn::is_reliable(bsn::MsgType::Nack));
}

TEST(ReliableSender, SendThenAckDeliversOnce) {
  Fixture f;
  EXPECT_EQ(f.sender.state(), bsn::SenderState::Idle);
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  EXPECT_EQ(f.sender.state(), bsn::SenderState::WaitAck);
  ASSERT_EQ(f.transport.writes.size(), 1U);

  bsn::FrameView view{};
  ASSERT_EQ(bsn::decode_frame(f.transport.writes[0].data(), f.transport.writes[0].size(), view),
            bsn::DecodeStatus::Ok);
  EXPECT_EQ(view.seq, 0);

  f.sender.on_ack(0);
  EXPECT_EQ(f.sender.state(), bsn::SenderState::Idle);
  EXPECT_EQ(f.sender.next_seq(), 1);
  ASSERT_EQ(f.listener.outcomes.size(), 1U);
  EXPECT_EQ(f.listener.outcomes[0].first, 0);
  EXPECT_EQ(f.listener.outcomes[0].second, bsn::TransferOutcome::Delivered);

  f.sender.on_ack(0);  // second ACK ignored
  EXPECT_EQ(f.listener.outcomes.size(), 1U);
  EXPECT_EQ(f.sender.stats().sent, 1U);
  EXPECT_EQ(f.sender.stats().delivered, 1U);
}

TEST(ReliableSender, BusyWhileInFlightHasNoSideEffects) {
  Fixture f;
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  EXPECT_EQ(f.sender.send(bsn::make_fan(false)), bsn::SendResult::Busy);
  EXPECT_EQ(f.transport.writes.size(), 1U);
  EXPECT_EQ(f.sender.next_seq(), 1);
  EXPECT_EQ(f.sender.stats().sent, 1U);
}

TEST(ReliableSender, RefusesUnreliableAndInvalidMessages) {
  Fixture f;
  EXPECT_EQ(f.sender.send(bsn::make_telemetry(1, bsn::SensorState::Idle, 0)), bsn::SendResult::NotReliable);
  EXPECT_EQ(f.sender.send(bsn::make_ack(0)), bsn::SendResult::NotReliable);

  const bsn::Message bad = bsn::make_log_chunk(4, 2, nullptr, 4);  // offset + len > total
  EXPECT_EQ(f.sender.send(bad), bsn::SendResult::InvalidMessage);

  EXPECT_TRUE(f.transport.writes.empty());
  EXPECT_EQ(f.sender.state(), bsn::SenderState::Idle);
  EXPECT_EQ(f.sender.next_seq(), 0);
  EXPECT_EQ(f.sender.stats().sent, 0U);
}

TEST(ReliableSender, TimeoutResendsIdenticalBytes) {
  Fixture f;
  ASSERT_EQ(f.sender.send(bsn::make_set_threshold(1000)), bsn::SendResult::Ok);

  f.clock.now = 499;
  f.sender.poll();
  EXPECT_EQ(f.transport.writes.size(), 1U);

  f.clock.now = 500;  // exactly at the deadline
  f.sender.poll();
  ASSERT_EQ(f.transport.writes.size(), 2U);
  EXPECT_EQ(f.transport.writes[1], f.transport.writes[0]);
  EXPECT_EQ(f.sender.stats().timeouts, 1U);
  EXPECT_EQ(f.sender.stats().retransmissions, 1U);
  EXPECT_EQ(f.sender.state(), bsn::SenderState::WaitAck);

  f.sender.poll();  // same instant: timer restarted, nothing more
  EXPECT_EQ(f.transport.writes.size(), 2U);

  f.clock.now = 1000;
  f.sender.poll();
  EXPECT_EQ(f.transport.writes.size(), 3U);
  EXPECT_EQ(f.transport.writes[2], f.transport.writes[0]);
}

TEST(ReliableSender, NackResendsImmediatelyAsRetry) {
  Fixture f;
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  f.sender.on_nack(0, bsn::NackReason::Busy);
  ASSERT_EQ(f.transport.writes.size(), 2U);
  EXPECT_EQ(f.transport.writes[1], f.transport.writes[0]);
  EXPECT_EQ(f.sender.stats().nacks, 1U);
  EXPECT_EQ(f.sender.stats().retransmissions, 1U);
  EXPECT_EQ(f.sender.stats().timeouts, 0U);
  EXPECT_TRUE(f.listener.outcomes.empty());
}

TEST(ReliableSender, NackForOtherSeqIgnored) {
  Fixture f;
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  f.sender.on_nack(5, bsn::NackReason::Busy);
  EXPECT_EQ(f.transport.writes.size(), 1U);
  EXPECT_EQ(f.sender.stats().nacks, 0U);
  EXPECT_EQ(f.sender.stats().retransmissions, 0U);
}

TEST(ReliableSender, NackWhenIdleIgnored) {
  Fixture f;
  f.sender.on_nack(0, bsn::NackReason::Busy);
  EXPECT_TRUE(f.transport.writes.empty());
  EXPECT_EQ(f.sender.stats().nacks, 0U);
}

TEST(ReliableSender, RetriesExhaustedFailsExactlyOnce) {
  Fixture f;  // 5 retries: 6 attempts
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  for (std::uint32_t i = 1; i <= 5; ++i) {
    f.clock.now = i * 500;
    f.sender.poll();
    EXPECT_EQ(f.transport.writes.size(), i + 1);
    EXPECT_TRUE(f.listener.outcomes.empty());
  }
  f.clock.now = 6 * 500;
  f.sender.poll();
  EXPECT_EQ(f.transport.writes.size(), 6U);
  ASSERT_EQ(f.listener.outcomes.size(), 1U);
  EXPECT_EQ(f.listener.outcomes[0].second, bsn::TransferOutcome::Failed);
  EXPECT_EQ(f.sender.state(), bsn::SenderState::Idle);
  EXPECT_EQ(f.sender.stats().failed, 1U);
  EXPECT_EQ(f.sender.stats().retransmissions, 5U);
  EXPECT_EQ(f.sender.stats().timeouts, 6U);

  f.clock.now = 100000;
  f.sender.poll();  // idle: nothing happens
  f.sender.on_ack(0);
  EXPECT_EQ(f.listener.outcomes.size(), 1U);

  // The sender is usable again, with the next SEQ.
  EXPECT_EQ(f.sender.send(bsn::make_fan(false)), bsn::SendResult::Ok);
  EXPECT_EQ(f.sender.next_seq(), 2);
}

TEST(ReliableSender, NacksCountAsRetriesAndFail) {
  bsn::ReliableConfig cfg;
  cfg.max_retries = 2;
  Fixture f(cfg);
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  f.sender.on_nack(0, bsn::NackReason::Busy);
  f.sender.on_nack(0, bsn::NackReason::Busy);
  EXPECT_TRUE(f.listener.outcomes.empty());
  f.sender.on_nack(0, bsn::NackReason::Busy);
  ASSERT_EQ(f.listener.outcomes.size(), 1U);
  EXPECT_EQ(f.listener.outcomes[0].second, bsn::TransferOutcome::Failed);
  EXPECT_EQ(f.transport.writes.size(), 3U);
  EXPECT_EQ(f.sender.stats().retransmissions, 2U);
  EXPECT_EQ(f.sender.stats().nacks, 3U);
}

TEST(ReliableSender, ZeroRetriesFailsOnFirstTimeout) {
  bsn::ReliableConfig cfg;
  cfg.max_retries = 0;
  cfg.timeout_ms = 100;
  Fixture f(cfg);
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  f.clock.now = 100;
  f.sender.poll();
  EXPECT_EQ(f.transport.writes.size(), 1U);
  ASSERT_EQ(f.listener.outcomes.size(), 1U);
  EXPECT_EQ(f.listener.outcomes[0].second, bsn::TransferOutcome::Failed);
}

TEST(ReliableSender, LinkLostFailsImmediately) {
  Fixture f;
  f.sender.link_lost();  // idle: nothing
  EXPECT_TRUE(f.listener.outcomes.empty());

  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  f.sender.link_lost();
  ASSERT_EQ(f.listener.outcomes.size(), 1U);
  EXPECT_EQ(f.listener.outcomes[0].first, 0);
  EXPECT_EQ(f.listener.outcomes[0].second, bsn::TransferOutcome::Failed);
  EXPECT_EQ(f.sender.state(), bsn::SenderState::Idle);
  EXPECT_EQ(f.sender.next_seq(), 1);  // link loss keeps the SEQ counter
}

TEST(ReliableSender, StaleAndForeignAckIgnored) {
  Fixture f;
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  f.sender.on_ack(0);
  ASSERT_EQ(f.sender.send(bsn::make_fan(false)), bsn::SendResult::Ok);  // SEQ 1

  f.sender.on_ack(0);    // late ACK for the previous frame
  f.sender.on_ack(200);  // foreign
  EXPECT_EQ(f.sender.state(), bsn::SenderState::WaitAck);
  EXPECT_EQ(f.listener.outcomes.size(), 1U);

  f.sender.on_ack(1);
  EXPECT_EQ(f.listener.outcomes.size(), 2U);
}

TEST(ReliableSender, SeqWrapsFrom255To0) {
  Fixture f;
  for (unsigned i = 0; i < 258; ++i) {
    ASSERT_EQ(f.sender.send(bsn::make_fan(i % 2 == 0)), bsn::SendResult::Ok);
    bsn::FrameView view{};
    const Bytes& last = f.transport.writes.back();
    ASSERT_EQ(bsn::decode_frame(last.data(), last.size(), view), bsn::DecodeStatus::Ok);
    EXPECT_EQ(view.seq, static_cast<std::uint8_t>(i));
    f.sender.on_ack(view.seq);
  }
  EXPECT_EQ(f.sender.next_seq(), 2);
  EXPECT_EQ(f.sender.stats().delivered, 258U);
}

TEST(ReliableSender, ResetFailsInFlightAndRestartsSeq) {
  Fixture f;
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  f.sender.on_ack(0);
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  f.sender.reset();
  ASSERT_EQ(f.listener.outcomes.size(), 2U);
  EXPECT_EQ(f.listener.outcomes[1].first, 1);
  EXPECT_EQ(f.listener.outcomes[1].second, bsn::TransferOutcome::Failed);
  EXPECT_EQ(f.sender.next_seq(), 0);
  EXPECT_EQ(f.sender.state(), bsn::SenderState::Idle);

  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  bsn::FrameView view{};
  const Bytes& last = f.transport.writes.back();
  ASSERT_EQ(bsn::decode_frame(last.data(), last.size(), view), bsn::DecodeStatus::Ok);
  EXPECT_EQ(view.seq, 0);
}

TEST(ReliableSender, WrapSafeClockNearUint32Max) {
  Fixture f;
  f.clock.now = 0xFFFFFF00U;
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);  // deadline wraps to 0xF4

  f.clock.now = 0xFFFFFFFFU;
  f.sender.poll();
  EXPECT_EQ(f.transport.writes.size(), 1U);

  f.clock.now = 0xF3U;  // wrapped, one ms before the deadline
  f.sender.poll();
  EXPECT_EQ(f.transport.writes.size(), 1U);

  f.clock.now = 0xF4U;
  f.sender.poll();
  EXPECT_EQ(f.transport.writes.size(), 2U);
}

TEST(ReliableSender, RefusedWriteIsRecoveredByTimeout) {
  Fixture f;
  f.transport.accept = false;
  ASSERT_EQ(f.sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  EXPECT_EQ(f.sender.state(), bsn::SenderState::WaitAck);
  f.transport.accept = true;
  f.clock.now = 500;
  f.sender.poll();
  EXPECT_EQ(f.transport.writes.size(), 2U);
}

class ChainingListener final : public bsn::SenderListener {
 public:
  void on_outcome(std::uint8_t /*seq*/, bsn::TransferOutcome outcome) override {
    outcomes.push_back(outcome);
    if (sender != nullptr && outcomes.size() == 1) {
      next_result = sender->send(bsn::make_fan(false));
    }
  }
  bsn::ReliableSender* sender = nullptr;
  bsn::SendResult next_result = bsn::SendResult::Busy;
  std::vector<bsn::TransferOutcome> outcomes;
};

TEST(ReliableSender, ListenerMayChainNextSend) {
  TestClock clock;
  RecordingTransport transport;
  ChainingListener listener;
  bsn::ReliableSender sender(transport, clock, listener);
  listener.sender = &sender;
  ASSERT_EQ(sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
  sender.on_ack(0);
  EXPECT_EQ(listener.next_result, bsn::SendResult::Ok);
  EXPECT_EQ(sender.state(), bsn::SenderState::WaitAck);
  EXPECT_EQ(transport.writes.size(), 2U);
  EXPECT_EQ(listener.outcomes.size(), 1U);
}

TEST(ReliableSender, ResetWithListenerSendingUsesNewSequence) {
  TestClock clock;
  RecordingTransport transport;
  ChainingListener listener;
  bsn::ReliableSender sender(transport, clock, listener);
  for (int i = 0; i < 5; ++i) {
    ASSERT_EQ(sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);
    sender.on_ack(sender.next_seq() == 0 ? 255 : static_cast<std::uint8_t>(sender.next_seq() - 1U));
  }
  ASSERT_EQ(sender.send(bsn::make_fan(true)), bsn::SendResult::Ok);  // SEQ 5 in flight
  listener.outcomes.clear();
  listener.sender = &sender;
  sender.reset();  // on_outcome(5, Failed) sends again from inside the listener
  EXPECT_EQ(listener.next_result, bsn::SendResult::Ok);
  ASSERT_EQ(transport.writes.size(), 7U);
  EXPECT_EQ(transport.writes.back()[3], 0U);  // SEQ byte of the frame sent on the new connection
  EXPECT_EQ(sender.next_seq(), 1U);
}

}  // namespace
