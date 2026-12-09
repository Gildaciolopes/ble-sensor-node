#include "bsn/endpoint.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <utility>
#include <vector>

#include "bsn/frame.hpp"
#include "bsn/messages.hpp"

namespace {

using Bytes = std::vector<std::uint8_t>;

class TestClock final : public bsn::Clock {
 public:
  std::uint32_t now_ms() const noexcept override { return now; }
  std::uint32_t now = 0;
};

/// One direction of a scripted link: records every packet; the test decides which ones reach the
/// other endpoint (deliver), and may deliver any packet any number of times (duplicate).
class Pipe final : public bsn::Transport {
 public:
  bool write(const std::uint8_t* data, std::size_t len) noexcept override {
    packets.emplace_back(data, data + len);
    return true;
  }
  std::vector<Bytes> packets;
};

struct Received {
  std::uint8_t seq;
  bsn::Message msg;
  Bytes data;  // LOG_CHUNK data copy
};

class RecordingHandler final : public bsn::MessageHandler {
 public:
  bsn::AckResult on_message(std::uint8_t seq, const bsn::Message& msg) override {
    Received r{seq, msg, {}};
    if (msg.type == bsn::MsgType::LogChunk && msg.log_chunk.data_len > 0) {
      r.data.assign(msg.log_chunk.data, msg.log_chunk.data + msg.log_chunk.data_len);
    }
    received.push_back(std::move(r));
    return result;
  }
  std::vector<Received> received;
  bsn::AckResult result = bsn::AckResult::Ok;  // returned for every message
};

class RecordingListener final : public bsn::SenderListener {
 public:
  void on_outcome(std::uint8_t seq, bsn::TransferOutcome outcome) override {
    outcomes.emplace_back(seq, outcome);
  }
  std::vector<std::pair<std::uint8_t, bsn::TransferOutcome>> outcomes;
};

Bytes raw_frame(std::uint8_t type, std::uint8_t seq, const Bytes& payload) {
  Bytes out(bsn::kMaxFrameSize);
  const bsn::EncodeResult r = bsn::encode_frame(type, seq, payload.empty() ? nullptr : payload.data(),
                                                payload.size(), out.data(), out.size());
  EXPECT_EQ(r.status, bsn::EncodeStatus::Ok);
  out.resize(r.size);
  return out;
}

bsn::FrameView view_of(const Bytes& packet) {
  bsn::FrameView v{};
  EXPECT_EQ(bsn::decode_frame(packet.data(), packet.size(), v), bsn::DecodeStatus::Ok);
  return v;
}

struct Nodes {
  Nodes() : a(a_to_b, clock, a_handler, a_listener), b(b_to_a, clock, b_handler, b_listener) {}

  void to_b(std::size_t i) { b.on_bytes(a_to_b.packets.at(i).data(), a_to_b.packets.at(i).size()); }
  void to_a(std::size_t i) { a.on_bytes(b_to_a.packets.at(i).data(), b_to_a.packets.at(i).size()); }

  TestClock clock;
  Pipe a_to_b;  // written by A
  Pipe b_to_a;  // written by B
  RecordingHandler a_handler, b_handler;
  RecordingListener a_listener, b_listener;
  bsn::Endpoint a;
  bsn::Endpoint b;
};

TEST(Endpoint, CommandAppliedOnceAndDelivered) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_set_threshold(1234)), bsn::SendResult::Ok);
  ASSERT_EQ(n.a_to_b.packets.size(), 1U);
  n.to_b(0);
  ASSERT_EQ(n.b_handler.received.size(), 1U);
  EXPECT_EQ(n.b_handler.received[0].seq, 0);
  EXPECT_EQ(n.b_handler.received[0].msg.type, bsn::MsgType::CmdSetThreshold);
  EXPECT_EQ(n.b_handler.received[0].msg.set_threshold.threshold_ppm, 1234);

  ASSERT_EQ(n.b_to_a.packets.size(), 1U);
  const bsn::FrameView ack = view_of(n.b_to_a.packets[0]);
  EXPECT_EQ(ack.type, static_cast<std::uint8_t>(bsn::MsgType::Ack));
  EXPECT_TRUE(n.a_listener.outcomes.empty());

  n.to_a(0);
  ASSERT_EQ(n.a_listener.outcomes.size(), 1U);
  EXPECT_EQ(n.a_listener.outcomes[0].second, bsn::TransferOutcome::Delivered);
  EXPECT_EQ(n.a.sender().state(), bsn::SenderState::Idle);
  EXPECT_EQ(n.b.receiver_stats().applied, 1U);
  EXPECT_EQ(n.a.sender().stats().retransmissions, 0U);
}

TEST(Endpoint, LostFrameIsResentAndAppliedOnce) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);
  // first copy dropped: never delivered
  n.clock.now = 500;
  n.a.poll();
  ASSERT_EQ(n.a_to_b.packets.size(), 2U);
  EXPECT_EQ(n.a_to_b.packets[1], n.a_to_b.packets[0]);
  n.to_b(1);
  n.to_a(0);
  EXPECT_EQ(n.b_handler.received.size(), 1U);
  ASSERT_EQ(n.a_listener.outcomes.size(), 1U);
  EXPECT_EQ(n.a_listener.outcomes[0].second, bsn::TransferOutcome::Delivered);
  EXPECT_EQ(n.a.sender().stats().retransmissions, 1U);
}

TEST(Endpoint, LostAckGivesDuplicateAckedNotReapplied) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);
  n.to_b(0);
  // ACK #0 lost
  n.clock.now = 500;
  n.a.poll();
  ASSERT_EQ(n.a_to_b.packets.size(), 2U);
  n.to_b(1);  // retransmission
  EXPECT_EQ(n.b_handler.received.size(), 1U);
  EXPECT_EQ(n.b.receiver_stats().applied, 1U);
  EXPECT_EQ(n.b.receiver_stats().duplicates, 1U);
  ASSERT_EQ(n.b_to_a.packets.size(), 2U);
  EXPECT_EQ(n.b_to_a.packets[1], n.b_to_a.packets[0]);

  n.to_a(1);
  ASSERT_EQ(n.a_listener.outcomes.size(), 1U);
  EXPECT_EQ(n.a_listener.outcomes[0].second, bsn::TransferOutcome::Delivered);
  n.to_a(0);  // the late original ACK: ignored
  EXPECT_EQ(n.a_listener.outcomes.size(), 1U);
}

TEST(Endpoint, LateDuplicateAfterNextFrameIsAckedNotApplied) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);
  n.to_b(0);
  n.to_a(0);
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(false)), bsn::SendResult::Ok);
  n.to_b(1);
  ASSERT_EQ(n.b_handler.received.size(), 2U);

  n.to_b(0);  // stale copy of frame 0 arrives late
  EXPECT_EQ(n.b_handler.received.size(), 2U);
  EXPECT_EQ(n.b.receiver_stats().duplicates, 1U);
  ASSERT_EQ(n.b_to_a.packets.size(), 3U);
  const bsn::FrameView ack = view_of(n.b_to_a.packets[2]);
  EXPECT_EQ(ack.seq, 0);

  n.to_a(2);  // stale ACK for 0 while 1 is in flight: ignored
  EXPECT_EQ(n.a.sender().state(), bsn::SenderState::WaitAck);
  EXPECT_EQ(n.a_listener.outcomes.size(), 1U);
  n.to_a(1);
  EXPECT_EQ(n.a_listener.outcomes.size(), 2U);
}

TEST(Endpoint, InvalidValueGetsNackAndIsNotApplied) {
  Nodes n;
  const Bytes bad = raw_frame(static_cast<std::uint8_t>(bsn::MsgType::CmdFan), 0, {2});
  n.b.on_bytes(bad.data(), bad.size());
  EXPECT_TRUE(n.b_handler.received.empty());
  ASSERT_EQ(n.b_to_a.packets.size(), 1U);
  const bsn::FrameView v = view_of(n.b_to_a.packets[0]);
  EXPECT_EQ(v.type, static_cast<std::uint8_t>(bsn::MsgType::Nack));
  EXPECT_EQ(v.seq, 0);
  bsn::Message m{};
  ASSERT_EQ(bsn::decode_message(v, m), bsn::PayloadError::Ok);
  EXPECT_EQ(m.nack.nacked_seq, 0);
  EXPECT_EQ(m.nack.reason, bsn::NackReason::InvalidValue);
  EXPECT_EQ(n.b.receiver_stats().nacks_sent, 1U);
  EXPECT_EQ(n.b.receiver_stats().applied, 0U);

  // last SEQ was not updated: a good frame with the same SEQ is still applied.
  const Bytes good = raw_frame(static_cast<std::uint8_t>(bsn::MsgType::CmdFan), 0, {1});
  n.b.on_bytes(good.data(), good.size());
  EXPECT_EQ(n.b_handler.received.size(), 1U);
}

TEST(Endpoint, UnknownTypeGetsNack02AndBadLengthNack03) {
  Nodes n;
  const Bytes unknown = raw_frame(0x30, 9, {1, 2, 3});
  n.b.on_bytes(unknown.data(), unknown.size());
  const Bytes bad_len = raw_frame(static_cast<std::uint8_t>(bsn::MsgType::CmdFan), 10, {});
  n.b.on_bytes(bad_len.data(), bad_len.size());

  ASSERT_EQ(n.b_to_a.packets.size(), 2U);
  bsn::Message m{};
  const bsn::FrameView v0 = view_of(n.b_to_a.packets[0]);
  ASSERT_EQ(bsn::decode_message(v0, m), bsn::PayloadError::Ok);
  EXPECT_EQ(v0.seq, 9);
  EXPECT_EQ(m.nack.nacked_seq, 9);
  EXPECT_EQ(m.nack.reason, bsn::NackReason::UnknownType);
  const bsn::FrameView v1 = view_of(n.b_to_a.packets[1]);
  ASSERT_EQ(bsn::decode_message(v1, m), bsn::PayloadError::Ok);
  EXPECT_EQ(m.nack.nacked_seq, 10);
  EXPECT_EQ(m.nack.reason, bsn::NackReason::BadLength);
  EXPECT_TRUE(n.b_handler.received.empty());
}

TEST(Endpoint, NackFromPeerTriggersImmediateResend) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);
  const Bytes nack = raw_frame(static_cast<std::uint8_t>(bsn::MsgType::Nack), 0,
                               {0, static_cast<std::uint8_t>(bsn::NackReason::InvalidValue)});
  n.a.on_bytes(nack.data(), nack.size());
  ASSERT_EQ(n.a_to_b.packets.size(), 2U);
  EXPECT_EQ(n.a_to_b.packets[1], n.a_to_b.packets[0]);
  EXPECT_EQ(n.a.sender().stats().nacks, 1U);
}

TEST(Endpoint, TelemetryDeliveredWithoutAckAndNotFiltered) {
  Nodes n;
  ASSERT_EQ(n.a.send_unreliable(bsn::make_telemetry(450, bsn::SensorState::Monitoring, 7)),
            bsn::SendResult::Ok);
  ASSERT_EQ(n.a.send_unreliable(bsn::make_status(1, 800, false)), bsn::SendResult::Ok);
  n.to_b(0);
  n.to_b(0);  // duplicate delivered again: no duplicate filtering
  n.to_b(1);
  ASSERT_EQ(n.b_handler.received.size(), 3U);
  EXPECT_EQ(n.b_handler.received[0].msg.type, bsn::MsgType::Telemetry);
  EXPECT_EQ(n.b_handler.received[0].msg.telemetry.ppm, 450);
  EXPECT_EQ(n.b_handler.received[2].msg.type, bsn::MsgType::Status);
  EXPECT_TRUE(n.b_to_a.packets.empty());

  // Separate rolling counter: 0, 1; the reliable SEQ is untouched.
  EXPECT_EQ(view_of(n.a_to_b.packets[0]).seq, 0);
  EXPECT_EQ(view_of(n.a_to_b.packets[1]).seq, 1);
  EXPECT_EQ(n.a.sender().next_seq(), 0);
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);
  EXPECT_EQ(view_of(n.a_to_b.packets[2]).seq, 0);
}

TEST(Endpoint, SendUnreliableRefusesOtherTypes) {
  Nodes n;
  EXPECT_EQ(n.a.send_unreliable(bsn::make_fan(true)), bsn::SendResult::NotReliable);
  EXPECT_EQ(n.a.send_unreliable(bsn::make_ack(0)), bsn::SendResult::NotReliable);
  EXPECT_EQ(n.a.send_reliable(bsn::make_status(1, 2, true)), bsn::SendResult::NotReliable);
  EXPECT_TRUE(n.a_to_b.packets.empty());
}

TEST(Endpoint, AckFramesEchoTheAnsweredSeq) {
  Nodes n;
  for (unsigned i = 0; i < 4; ++i) {
    ASSERT_EQ(n.a.send_reliable(bsn::make_fan(i % 2 == 0)), bsn::SendResult::Ok);
    n.to_b(i);
    n.to_a(i);
  }
  ASSERT_EQ(n.b_to_a.packets.size(), 4U);
  const bsn::FrameView v = view_of(n.b_to_a.packets[3]);
  EXPECT_EQ(v.seq, 3);
  bsn::Message m{};
  ASSERT_EQ(bsn::decode_message(v, m), bsn::PayloadError::Ok);
  EXPECT_EQ(m.type, bsn::MsgType::Ack);
  EXPECT_EQ(m.ack.acked_seq, 3);
}

TEST(Endpoint, BothDirectionsInFlightAtOnce) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);
  ASSERT_EQ(n.b.send_reliable(bsn::make_set_threshold(900)), bsn::SendResult::Ok);
  n.to_b(0);
  n.to_a(0);  // index 0 of b_to_a is B's command (written before the ACK)
  ASSERT_EQ(n.b_to_a.packets.size(), 2U);
  ASSERT_EQ(n.a_to_b.packets.size(), 2U);
  n.to_a(1);  // ACK for A's command
  n.to_b(1);  // ACK for B's command
  EXPECT_EQ(n.b_handler.received.size(), 1U);
  EXPECT_EQ(n.a_handler.received.size(), 1U);
  ASSERT_EQ(n.a_listener.outcomes.size(), 1U);
  ASSERT_EQ(n.b_listener.outcomes.size(), 1U);
  EXPECT_EQ(n.a_listener.outcomes[0].second, bsn::TransferOutcome::Delivered);
  EXPECT_EQ(n.b_listener.outcomes[0].second, bsn::TransferOutcome::Delivered);
}

TEST(Endpoint, LogChunkDataReachesHandler) {
  Nodes n;
  const Bytes data{1, 2, 3, 4, 5};
  ASSERT_EQ(n.a.send_reliable(bsn::make_log_chunk(10, 5, data.data(), 5)), bsn::SendResult::Ok);
  n.to_b(0);
  ASSERT_EQ(n.b_handler.received.size(), 1U);
  EXPECT_EQ(n.b_handler.received[0].msg.log_chunk.total_len, 10);
  EXPECT_EQ(n.b_handler.received[0].msg.log_chunk.offset, 5);
  EXPECT_EQ(n.b_handler.received[0].data, data);
}

TEST(Endpoint, ResetClearsDuplicateStateAndAbortsInFlight) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);
  n.to_b(0);
  ASSERT_EQ(n.b_handler.received.size(), 1U);

  n.b.reset();
  n.to_b(0);  // same SEQ 0 again: accepted as the first frame of a new connection
  EXPECT_EQ(n.b_handler.received.size(), 2U);

  ASSERT_EQ(n.b.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);  // SEQ 0 on b
  ASSERT_EQ(n.b.send_reliable(bsn::make_fan(true)), bsn::SendResult::Busy);
  n.b.reset();
  ASSERT_EQ(n.b_listener.outcomes.size(), 1U);
  EXPECT_EQ(n.b_listener.outcomes[0].second, bsn::TransferOutcome::Failed);
  EXPECT_EQ(n.b.sender().next_seq(), 0);
  EXPECT_EQ(n.b.sender().state(), bsn::SenderState::Idle);
}

TEST(Endpoint, ResetClearsPartialFrameInParser) {
  Nodes n;
  const Bytes frame = raw_frame(static_cast<std::uint8_t>(bsn::MsgType::CmdFan), 0, {1});
  n.b.on_bytes(frame.data(), 4);  // partial
  n.b.reset();
  n.b.on_bytes(frame.data() + 4, frame.size() - 4);  // tail alone must not complete a frame
  EXPECT_TRUE(n.b_handler.received.empty());
  n.b.on_bytes(frame.data(), frame.size());
  EXPECT_EQ(n.b_handler.received.size(), 1U);
}

TEST(Endpoint, LinkLostFailsInFlight) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);
  n.a.link_lost();
  ASSERT_EQ(n.a_listener.outcomes.size(), 1U);
  EXPECT_EQ(n.a_listener.outcomes[0].second, bsn::TransferOutcome::Failed);
}

TEST(Endpoint, DuplicateWindowBoundary) {
  Nodes n;
  const auto silence = static_cast<std::uint8_t>(bsn::MsgType::CmdSilenceAlarm);
  const Bytes f200 = raw_frame(silence, 200, {});
  n.b.on_bytes(f200.data(), f200.size());  // first frame accepted whatever its SEQ
  ASSERT_EQ(n.b_handler.received.size(), 1U);

  const Bytes f73 = raw_frame(silence, 73, {});  // 127 behind: duplicate
  n.b.on_bytes(f73.data(), f73.size());
  EXPECT_EQ(n.b_handler.received.size(), 1U);
  EXPECT_EQ(n.b.receiver_stats().duplicates, 1U);

  const Bytes f72 = raw_frame(silence, 72, {});  // 128 behind: treated as ahead, new
  n.b.on_bytes(f72.data(), f72.size());
  EXPECT_EQ(n.b_handler.received.size(), 2U);

  const Bytes f72b = raw_frame(silence, 72, {});  // now equal to last: duplicate
  n.b.on_bytes(f72b.data(), f72b.size());
  EXPECT_EQ(n.b_handler.received.size(), 2U);
  EXPECT_EQ(n.b.receiver_stats().duplicates, 2U);

  const Bytes f73b = raw_frame(silence, 73, {});  // expected next: new
  n.b.on_bytes(f73b.data(), f73b.size());
  EXPECT_EQ(n.b_handler.received.size(), 3U);
}

TEST(Endpoint, SeqWrapAcrossReceiver) {
  Nodes n;
  for (unsigned i = 0; i < 300; ++i) {
    ASSERT_EQ(n.a.send_reliable(bsn::make_fan(i % 2 == 0)), bsn::SendResult::Ok);
    n.to_b(i);
    n.to_a(i);
  }
  EXPECT_EQ(n.b_handler.received.size(), 300U);
  EXPECT_EQ(n.b.receiver_stats().duplicates, 0U);
  EXPECT_EQ(n.a_listener.outcomes.size(), 300U);
}

TEST(Endpoint, CorruptFrameGetsNoNackAndIsCounted) {
  Nodes n;
  Bytes frame = raw_frame(static_cast<std::uint8_t>(bsn::MsgType::CmdFan), 0, {1});
  frame[6] = static_cast<std::uint8_t>(frame[6] ^ 0x01U);
  n.b.on_bytes(frame.data(), frame.size());
  EXPECT_TRUE(n.b_handler.received.empty());
  EXPECT_TRUE(n.b_to_a.packets.empty());
  EXPECT_EQ(n.b.parser_stats().bad_crc, 1U);
}

TEST(Endpoint, InvalidAckAndTelemetryAreDroppedAndCounted) {
  Nodes n;
  const Bytes bad_ack = raw_frame(static_cast<std::uint8_t>(bsn::MsgType::Ack), 0, {});
  const Bytes bad_tel = raw_frame(static_cast<std::uint8_t>(bsn::MsgType::Telemetry), 0, {1, 2});
  n.b.on_bytes(bad_ack.data(), bad_ack.size());
  n.b.on_bytes(bad_tel.data(), bad_tel.size());
  EXPECT_EQ(n.b.receiver_stats().dropped_invalid, 2U);
  EXPECT_TRUE(n.b_handler.received.empty());
  EXPECT_TRUE(n.b_to_a.packets.empty());
}

TEST(Endpoint, ParserHandlesByteAtATime) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_set_threshold(77)), bsn::SendResult::Ok);
  for (const std::uint8_t byte : n.a_to_b.packets[0]) n.b.on_bytes(&byte, 1);
  ASSERT_EQ(n.b_handler.received.size(), 1U);
  EXPECT_EQ(n.b_handler.received[0].msg.set_threshold.threshold_ppm, 77);
}

// ---- ACK result (F8) ----

bsn::AckResult ack_result_of(const Bytes& packet) {
  bsn::Message m{};
  EXPECT_EQ(bsn::decode_message(view_of(packet), m), bsn::PayloadError::Ok);
  EXPECT_EQ(m.type, bsn::MsgType::Ack);
  return m.ack.result;
}

TEST(Endpoint, AckCarriesTheHandlerResult) {
  Nodes n;
  n.b_handler.result = bsn::AckResult::RejectedState;
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(true)), bsn::SendResult::Ok);
  n.to_b(0);
  ASSERT_EQ(n.b_to_a.packets.size(), 1U);
  EXPECT_EQ(ack_result_of(n.b_to_a.packets[0]), bsn::AckResult::RejectedState);
  n.to_a(0);
  ASSERT_EQ(n.a_listener.outcomes.size(), 1U);
  EXPECT_EQ(n.a_listener.outcomes[0].second, bsn::TransferOutcome::Delivered);  // delivered, not retried
  EXPECT_EQ(n.a.sender().last_result(), bsn::AckResult::RejectedState);
  EXPECT_EQ(n.a.sender().stats().retransmissions, 0U);
}

TEST(Endpoint, DuplicateIsReAckedWithTheOriginalResult) {
  Nodes n;
  n.b_handler.result = bsn::AckResult::RejectedValue;
  ASSERT_EQ(n.a.send_reliable(bsn::make_fan(false)), bsn::SendResult::Ok);
  n.to_b(0);                                // ACK #0 is lost
  n.b_handler.result = bsn::AckResult::Ok;  // a re-application would now say OK
  n.clock.now = 500;
  n.a.poll();
  n.to_b(1);  // retransmission: duplicate
  EXPECT_EQ(n.b_handler.received.size(), 1U);
  ASSERT_EQ(n.b_to_a.packets.size(), 2U);
  EXPECT_EQ(ack_result_of(n.b_to_a.packets[1]), bsn::AckResult::RejectedValue);
  n.to_a(1);
  EXPECT_EQ(n.a.sender().last_result(), bsn::AckResult::RejectedValue);
}

TEST(Endpoint, ResetForgetsTheStoredResult) {
  Nodes n;
  n.b_handler.result = bsn::AckResult::Busy;
  ASSERT_EQ(n.a.send_reliable(bsn::make_get_log()), bsn::SendResult::Ok);
  n.to_b(0);
  n.a.reset();
  n.b.reset();
  n.b_handler.result = bsn::AckResult::Ok;
  ASSERT_EQ(n.a.send_reliable(bsn::make_get_log()), bsn::SendResult::Ok);  // SEQ 0 again
  n.to_b(1);
  EXPECT_EQ(n.b_handler.received.size(), 2U);  // applied: new connection, not a duplicate
  EXPECT_EQ(ack_result_of(n.b_to_a.packets.back()), bsn::AckResult::Ok);
}

TEST(Endpoint, OneByteAckFromAnOlderPeerIsDropped) {
  Nodes n;
  ASSERT_EQ(n.a.send_reliable(bsn::make_set_threshold(400)), bsn::SendResult::Ok);
  const Bytes old_ack = raw_frame(static_cast<std::uint8_t>(bsn::MsgType::Ack), 0, {0});
  n.a.on_bytes(old_ack.data(), old_ack.size());
  EXPECT_EQ(n.a.receiver_stats().dropped_invalid, 1U);
  EXPECT_TRUE(n.a_listener.outcomes.empty());
  EXPECT_EQ(n.a.sender().state(), bsn::SenderState::WaitAck);
}

}  // namespace
