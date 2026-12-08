#include "bsn/parser.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <initializer_list>
#include <iterator>
#include <vector>

#include "bsn/frame.hpp"
#include "test_util.hpp"

namespace {

using bsn::FrameParser;
using bsn_test::CollectingSink;
using bsn_test::hex;

using Bytes = std::vector<std::uint8_t>;

struct Vector {
  const char* name;
  std::uint8_t type;
  std::uint8_t seq;
  const char* payload;
  const char* frame;
};

// Same vectors as specs/001-frame-codec/contracts/test-vectors.md.
const Vector kVectors[] = {
    {"telemetry", 0x01, 40, "B4 00 01 15 0E 00 00", "A5 01 01 28 07 00 B4 00 01 15 0E 00 00 28 B8"},
    {"status", 0x02, 1, "00 01 5E 01 01", "A5 01 02 01 05 00 00 01 5E 01 01 04 66"},
    {"set_threshold", 0x10, 12, "5E 01", "A5 01 10 0C 02 00 5E 01 F9 08"},
    {"fan", 0x11, 13, "01", "A5 01 11 0D 01 00 01 2C FB"},
    {"silence", 0x12, 14, "", "A5 01 12 0E 00 00 93 56"},
    {"get_log", 0x13, 255, "", "A5 01 13 FF 00 00 45 F4"},
    {"log_chunk", 0x20, 7, "0A 00 04 00 DE AD BE EF", "A5 01 20 07 08 00 0A 00 04 00 DE AD BE EF B3 33"},
    {"ack", 0x7E, 41, "0C", "A5 01 7E 29 01 00 0C 1B AB"},
    {"nack", 0x7F, 41, "0C 01", "A5 01 7F 29 02 00 0C 01 DC D1"},
};

const char* const kTelemetry = "A5 01 01 28 07 00 B4 00 01 15 0E 00 00 28 B8";

void feed(FrameParser& parser, CollectingSink& sink, const Bytes& bytes) {
  parser.feed(bytes.data(), bytes.size(), sink);
}

void feed_in_pieces(FrameParser& parser, CollectingSink& sink, const Bytes& bytes, std::size_t piece) {
  for (std::size_t i = 0; i < bytes.size(); i += piece) {
    const std::size_t n = std::min(piece, bytes.size() - i);
    parser.feed(bytes.data() + i, n, sink);
  }
}

void expect_vector(const CollectingSink::Frame& f, const Vector& v) {
  EXPECT_EQ(f.type, v.type) << v.name;
  EXPECT_EQ(f.seq, v.seq) << v.name;
  EXPECT_EQ(f.payload, hex(v.payload)) << v.name;
}

Bytes concat(std::initializer_list<Bytes> parts) {
  Bytes out;
  for (const auto& p : parts) {
    out.insert(out.end(), p.begin(), p.end());
  }
  return out;
}

TEST(Parser, VectorsWholeBuffer) {
  for (const auto& v : kVectors) {
    FrameParser parser;
    CollectingSink sink;
    feed(parser, sink, hex(v.frame));
    ASSERT_EQ(sink.frames.size(), 1U) << v.name;
    expect_vector(sink.frames[0], v);
    EXPECT_EQ(parser.pending(), 0U) << v.name;
    EXPECT_EQ(parser.stats().frames, 1U) << v.name;
    EXPECT_EQ(parser.stats().bytes_discarded, 0U) << v.name;
  }
}

TEST(Parser, VectorsOneByteAtATime) {
  for (const auto& v : kVectors) {
    FrameParser parser;
    CollectingSink sink;
    feed_in_pieces(parser, sink, hex(v.frame), 1);
    ASSERT_EQ(sink.frames.size(), 1U) << v.name;
    expect_vector(sink.frames[0], v);
    EXPECT_EQ(parser.pending(), 0U) << v.name;
  }
}

TEST(Parser, VectorsEveryTwoWaySplit) {
  for (const auto& v : kVectors) {
    const Bytes frame = hex(v.frame);
    for (std::size_t cut = 0; cut <= frame.size(); ++cut) {
      FrameParser parser;
      CollectingSink sink;
      parser.feed(frame.data(), cut, sink);
      parser.feed(frame.data() + cut, frame.size() - cut, sink);
      ASSERT_EQ(sink.frames.size(), 1U) << v.name << " cut=" << cut;
      expect_vector(sink.frames[0], v);
      EXPECT_EQ(parser.pending(), 0U) << v.name << " cut=" << cut;
    }
  }
}

TEST(Parser, BackToBackFramesInOneBuffer) {
  Bytes stream;
  for (const auto& v : kVectors) {
    const Bytes f = hex(v.frame);
    stream.insert(stream.end(), f.begin(), f.end());
  }
  for (const std::size_t piece : {stream.size(), std::size_t{1}, std::size_t{7}}) {
    FrameParser parser;
    CollectingSink sink;
    feed_in_pieces(parser, sink, stream, piece);
    ASSERT_EQ(sink.frames.size(), std::size(kVectors)) << "piece=" << piece;
    for (std::size_t i = 0; i < std::size(kVectors); ++i) {
      expect_vector(sink.frames[i], kVectors[i]);
    }
    EXPECT_EQ(parser.stats().bytes_discarded, 0U);
    EXPECT_EQ(parser.pending(), 0U);
  }
}

TEST(Parser, MaxPayloadFrameDelivered) {
  Bytes payload(bsn::kMaxPayload);
  for (std::size_t i = 0; i < payload.size(); ++i) {
    payload[i] = static_cast<std::uint8_t>(i * 7U);
  }
  std::array<std::uint8_t, bsn::kMaxFrameSize> out{};
  const auto r = bsn::encode_frame(0x20, 3, payload.data(), payload.size(), out.data(), out.size());
  ASSERT_EQ(r.status, bsn::EncodeStatus::Ok);
  FrameParser parser;
  CollectingSink sink;
  feed_in_pieces(parser, sink, Bytes(out.begin(), out.begin() + static_cast<long>(r.size)), 13);
  ASSERT_EQ(sink.frames.size(), 1U);
  EXPECT_EQ(sink.frames[0].payload, payload);
  EXPECT_EQ(parser.pending(), 0U);
}

TEST(Parser, GarbageAndStrayStartBytesBeforeFrame) {
  const Bytes garbage = hex("00 FF A5 A5 01 7B A5 02 13 A5");
  const Bytes frame = hex(kTelemetry);
  for (const std::size_t piece : {std::size_t{1}, std::size_t{5}, garbage.size() + frame.size()}) {
    FrameParser parser;
    CollectingSink sink;
    feed_in_pieces(parser, sink, concat({garbage, frame}), piece);
    ASSERT_EQ(sink.frames.size(), 1U) << "piece=" << piece;
    expect_vector(sink.frames[0], kVectors[0]);
    EXPECT_EQ(parser.pending(), 0U);
  }
}

TEST(Parser, CorruptedFrameThenValidFrame) {
  Bytes bad = hex(kVectors[1].frame);
  bad[8] ^= 0x40U;  // payload byte
  const Bytes good = hex(kVectors[2].frame);
  FrameParser parser;
  CollectingSink sink;
  feed_in_pieces(parser, sink, concat({bad, good}), 1);
  ASSERT_EQ(sink.frames.size(), 1U);
  expect_vector(sink.frames[0], kVectors[2]);
  EXPECT_EQ(parser.stats().bad_crc, 1U);
  EXPECT_EQ(parser.stats().frames, 1U);
}

TEST(Parser, CorruptedCrcBytesThenValidFrame) {
  Bytes bad = hex(kTelemetry);
  bad.back() ^= 0x01U;
  FrameParser parser;
  CollectingSink sink;
  feed(parser, sink, concat({bad, hex(kTelemetry)}));
  ASSERT_EQ(sink.frames.size(), 1U);
  EXPECT_EQ(parser.stats().bad_crc, 1U);
  EXPECT_EQ(parser.stats().bytes_discarded, bad.size());
}

TEST(Parser, TruncatedFrameWithLargeLenDoesNotSwallowFollowingFrames) {
  // Header claims LEN = 500, then the sender dies after 2 payload bytes. Valid frames follow.
  const Bytes truncated = hex("A5 01 01 00 F4 01 11 22");
  Bytes stream = truncated;
  constexpr std::size_t kFollowing = 40;  // 40 * 15 = 600 bytes >= 508 needed to resolve the candidate
  const Bytes frame = hex(kTelemetry);
  for (std::size_t i = 0; i < kFollowing; ++i) {
    stream.insert(stream.end(), frame.begin(), frame.end());
  }
  for (const std::size_t piece : {std::size_t{1}, std::size_t{64}, stream.size()}) {
    FrameParser parser;
    CollectingSink sink;
    feed_in_pieces(parser, sink, stream, piece);
    ASSERT_EQ(sink.frames.size(), kFollowing) << "piece=" << piece;
    for (const auto& f : sink.frames) {
      EXPECT_EQ(f.type, 0x01);
      EXPECT_EQ(f.seq, 40);
    }
    EXPECT_EQ(parser.stats().bad_crc, 1U);
    EXPECT_EQ(parser.stats().bytes_discarded, truncated.size());
    EXPECT_EQ(parser.pending(), 0U);
  }
}

TEST(Parser, BadVersionRejectedAtHeaderTime) {
  FrameParser parser;
  CollectingSink sink;
  feed(parser, sink, hex("A5"));
  EXPECT_EQ(parser.pending(), 1U);
  feed(parser, sink, hex("02"));
  EXPECT_EQ(parser.pending(), 0U);
  EXPECT_EQ(parser.stats().bad_version, 1U);
  EXPECT_EQ(parser.stats().bytes_discarded, 2U);
  EXPECT_TRUE(sink.frames.empty());
}

TEST(Parser, BadVersionRescansTheBytesAfterTheRejectedSof) {
  FrameParser parser;
  CollectingSink sink;
  feed(parser, sink, concat({hex("A5 02"), hex(kTelemetry)}));
  ASSERT_EQ(sink.frames.size(), 1U);
  EXPECT_EQ(parser.stats().bad_version, 1U);
}

TEST(Parser, OversizedLenRejectedAtHeaderTime) {
  const Bytes header = hex("A5 01 01 00 FB 01");  // LEN = 507 > kMaxPayload
  FrameParser parser;
  CollectingSink sink;
  for (std::size_t i = 0; i + 1 < header.size(); ++i) {
    feed(parser, sink, Bytes{header[i]});
  }
  EXPECT_EQ(parser.pending(), 5U);
  feed(parser, sink, Bytes{header.back()});
  EXPECT_EQ(parser.pending(), 0U);
  EXPECT_EQ(parser.stats().bad_length, 1U);
  EXPECT_EQ(parser.stats().bytes_discarded, header.size());
  EXPECT_TRUE(sink.frames.empty());
}

TEST(Parser, CorruptedSofLosesOnlyThatFrame) {
  Bytes bad = hex(kTelemetry);
  bad[0] = 0x5A;
  FrameParser parser;
  CollectingSink sink;
  feed_in_pieces(parser, sink, concat({bad, hex(kVectors[1].frame), hex(kVectors[2].frame)}), 3);
  ASSERT_EQ(sink.frames.size(), 2U);
  expect_vector(sink.frames[0], kVectors[1]);
  expect_vector(sink.frames[1], kVectors[2]);
  EXPECT_EQ(parser.stats().bytes_discarded, bad.size());
}

TEST(Parser, StreamOfOnlyStartBytesNeverStalls) {
  FrameParser parser;
  CollectingSink sink;
  const Bytes one = hex("A5");
  for (int i = 0; i < 5000; ++i) {
    feed(parser, sink, one);
    ASSERT_LE(parser.pending(), bsn::kMaxFrameSize);
  }
  EXPECT_TRUE(sink.frames.empty());
  feed(parser, sink, hex(kTelemetry));
  EXPECT_EQ(sink.frames.size(), 1U);
}

TEST(Parser, StreamOfHeaderLookalikesNeverStalls) {
  // "A5 01" repeated reads as SOF, VER, TYPE=A5, SEQ=01, LEN=0x01A5: a long candidate each time.
  FrameParser parser;
  CollectingSink sink;
  const Bytes pair = hex("A5 01");
  for (int i = 0; i < 5000; ++i) {
    feed(parser, sink, pair);
    ASSERT_LE(parser.pending(), bsn::kMaxFrameSize);
  }
  EXPECT_TRUE(sink.frames.empty());
  // Filler flushes the pending candidates, then a valid frame is found.
  feed(parser, sink, Bytes(bsn::kMaxFrameSize, 0x00));
  feed(parser, sink, hex(kTelemetry));
  EXPECT_EQ(sink.frames.size(), 1U);
}

TEST(Parser, PartialFrameStaysPending) {
  const Bytes frame = hex(kVectors[6].frame);
  FrameParser parser;
  CollectingSink sink;
  parser.feed(frame.data(), 10, sink);
  EXPECT_EQ(parser.pending(), 10U);
  EXPECT_TRUE(sink.frames.empty());
  parser.feed(frame.data() + 10, frame.size() - 10, sink);
  EXPECT_EQ(parser.pending(), 0U);
  ASSERT_EQ(sink.frames.size(), 1U);
  expect_vector(sink.frames[0], kVectors[6]);
}

TEST(Parser, ResetDropsPartialFrameAndKeepsStats) {
  const Bytes frame = hex(kVectors[6].frame);
  FrameParser parser;
  CollectingSink sink;
  feed(parser, sink, hex(kTelemetry));
  ASSERT_EQ(parser.stats().frames, 1U);
  parser.feed(frame.data(), 10, sink);
  ASSERT_EQ(parser.pending(), 10U);
  parser.reset();
  EXPECT_EQ(parser.pending(), 0U);
  EXPECT_EQ(parser.stats().frames, 1U);
  // The tail of the dropped frame must not produce a frame on its own.
  parser.feed(frame.data() + 10, frame.size() - 10, sink);
  EXPECT_EQ(sink.frames.size(), 1U);
  // A fresh frame parses normally.
  feed(parser, sink, frame);
  ASSERT_EQ(sink.frames.size(), 2U);
  expect_vector(sink.frames[1], kVectors[6]);
}

TEST(Parser, StatsCountEachReason) {
  const Bytes garbage = hex("00 FF");                 // 2 discarded
  const Bytes bad_version = hex("A5 02");             // 1 bad_version, 2 discarded
  const Bytes bad_length = hex("A5 01 01 00 FB 01");  // 1 bad_length, 6 discarded
  Bytes bad_crc = hex(kTelemetry);                    // 1 bad_crc, 15 discarded
  bad_crc.back() ^= 0x01U;
  const Bytes good = hex(kTelemetry);

  FrameParser parser;
  CollectingSink sink;
  feed(parser, sink, concat({garbage, good, bad_version, bad_length, bad_crc, good}));
  EXPECT_EQ(sink.frames.size(), 2U);
  EXPECT_EQ(parser.stats().frames, 2U);
  EXPECT_EQ(parser.stats().bad_version, 1U);
  EXPECT_EQ(parser.stats().bad_length, 1U);
  EXPECT_EQ(parser.stats().bad_crc, 1U);
  EXPECT_EQ(parser.stats().bytes_discarded, 2U + 2U + 6U + 15U);
  EXPECT_EQ(parser.pending(), 0U);
}

// Records rejection reasons in order, on top of collecting frames.
class RejectSink : public CollectingSink {
 public:
  void on_reject(bsn::RejectReason reason) override { reasons.push_back(reason); }
  std::vector<bsn::RejectReason> reasons;
};

TEST(ParserReject, ReportsEachReasonOncePerCandidate) {
  using bsn::RejectReason;
  Bytes bad_crc = hex(kTelemetry);
  bad_crc.back() ^= 0x01U;
  const Bytes stream = concat({hex("A5 02"), hex("A5 01 01 00 FB 01"), bad_crc, hex(kTelemetry)});
  FrameParser parser;
  RejectSink sink;
  feed(parser, sink, stream);
  ASSERT_EQ(sink.frames.size(), 1U);
  EXPECT_EQ(sink.reasons, (std::vector<RejectReason>{RejectReason::BadVersion, RejectReason::BadLength,
                                                     RejectReason::BadCrc}));
  EXPECT_EQ(parser.stats().bad_version, 1U);
  EXPECT_EQ(parser.stats().bad_length, 1U);
  EXPECT_EQ(parser.stats().bad_crc, 1U);
}

TEST(ParserReject, ByteWiseFeedGivesSameReasons) {
  Bytes bad_crc = hex(kTelemetry);
  bad_crc.back() ^= 0x01U;
  FrameParser parser;
  RejectSink sink;
  feed_in_pieces(parser, sink, bad_crc, 1);
  ASSERT_EQ(sink.reasons.size(), 1U);
  EXPECT_EQ(sink.reasons[0], bsn::RejectReason::BadCrc);
}

TEST(ParserReject, DefaultHookKeepsExistingSinksWorking) {
  Bytes bad_crc = hex(kTelemetry);
  bad_crc.back() ^= 0x01U;
  FrameParser parser;
  CollectingSink sink;  // does not override on_reject
  feed(parser, sink, concat({bad_crc, hex(kTelemetry)}));
  EXPECT_EQ(sink.frames.size(), 1U);
  EXPECT_EQ(parser.stats().bad_crc, 1U);
}

TEST(ParserReject, ValidFramesNeverReject) {
  FrameParser parser;
  RejectSink sink;
  for (const auto& v : kVectors) {
    feed(parser, sink, hex(v.frame));
  }
  EXPECT_TRUE(sink.reasons.empty());
  EXPECT_EQ(sink.frames.size(), std::size(kVectors));
}

}  // namespace
