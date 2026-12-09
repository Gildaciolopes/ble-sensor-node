// Host tests (PlatformIO `native`, Unity) for the pure firmware helpers.
#include <unity.h>

#include <cstring>
#include <string>

#include "bsn/clock.hpp"
#include "bsn/event_log.hpp"
#include "bsn/frame.hpp"
#include "bsn/sensor.hpp"
#include "bsn_fw.hpp"

using bsnfw::HexError;
using bsnfw::HexEvent;
using bsnfw::HexLineReader;

namespace {

HexEvent feed_all(HexLineReader& r, const std::string& text) {
  // The last event other than None (the LF of a CRLF yields None after the line's result).
  HexEvent last = HexEvent::None;
  for (const char c : text) {
    const HexEvent e = r.feed(c);
    if (e != HexEvent::None) last = e;
  }
  return last;
}

class FakeClock final : public bsn::Clock {
 public:
  std::uint32_t now_ms() const noexcept override { return now; }
  std::uint32_t now = 0;
};

const std::uint8_t kSetThreshold400[] = {0xA5, 0x01, 0x10, 0x00, 0x02, 0x00, 0x90, 0x01, 0x89, 0xB6};

}  // namespace

void setUp() {}
void tearDown() {}

void test_hex_valid_line() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "A50110000200900189B6\n"));
  TEST_ASSERT_EQUAL_UINT(sizeof kSetThreshold400, r.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kSetThreshold400, r.bytes(), sizeof kSetThreshold400);
  TEST_ASSERT_EQUAL(HexError::None, r.error());
}

void test_hex_separators_prefix_and_case() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "0xa5 01:10,00\t02 0x00 90 01 89 b6\r\n"));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kSetThreshold400, r.bytes(), sizeof kSetThreshold400);
}

void test_hex_cr_only_ends_a_line() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "A50110000200900189B6\r"));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kSetThreshold400, r.bytes(), sizeof kSetThreshold400);
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "A50110000200900189B6\r\n"));
  TEST_ASSERT_EQUAL_UINT(sizeof kSetThreshold400, r.size());
}

void test_hex_device_output_line_can_be_pasted_back() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Bytes,
                    feed_all(r, "> A50110000200900189B6  # CMD SET_THRESHOLD seq=0 value=400ppm crc=OK\n"));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kSetThreshold400, r.bytes(), sizeof kSetThreshold400);
}

void test_hex_comment_is_ignored() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "A5 01 10 00 02 00 90 01 89 B6  # CMD SET_THRESHOLD zz\n"));
  TEST_ASSERT_EQUAL_UINT(sizeof kSetThreshold400, r.size());
}

void test_hex_blank_and_comment_only_lines_yield_nothing() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::None, feed_all(r, "\n"));
  TEST_ASSERT_EQUAL(HexEvent::None, feed_all(r, "   \r\n"));
  TEST_ASSERT_EQUAL(HexEvent::None, feed_all(r, "# only a comment\n"));
}

void test_hex_odd_digit_count_is_rejected() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Error, feed_all(r, "A50\n"));
  TEST_ASSERT_EQUAL(HexError::NotHex, r.error());
  TEST_ASSERT_EQUAL_UINT(0, r.size());
}

void test_hex_invalid_character_is_rejected_whole_line() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Error, feed_all(r, "A5 01 ZZ 10\n"));
  TEST_ASSERT_EQUAL(HexError::NotHex, r.error());
  TEST_ASSERT_EQUAL_UINT(0, r.size());
}

void test_hex_bare_prefix_is_rejected() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Error, feed_all(r, "0x\n"));
  TEST_ASSERT_EQUAL(HexError::NotHex, r.error());
}

void test_hex_recovers_after_error() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Error, feed_all(r, "XX\n"));
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "A50110000200900189B6\n"));
  TEST_ASSERT_EQUAL_UINT(sizeof kSetThreshold400, r.size());
}

void test_hex_too_long_line_is_rejected_and_reader_resets() {
  HexLineReader r;
  const std::string longline(bsnfw::kMaxHexLine + 10, 'A');
  TEST_ASSERT_EQUAL(HexEvent::Error, feed_all(r, longline + "\n"));
  TEST_ASSERT_EQUAL(HexError::TooLong, r.error());
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "A5 01\n"));
  TEST_ASSERT_EQUAL_UINT(2, r.size());
}

void test_hex_line_of_exact_max_length_is_accepted() {
  HexLineReader r;
  const std::string line(bsnfw::kMaxHexLine, 'A');
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, line + "\n"));
  TEST_ASSERT_EQUAL_UINT(bsnfw::kMaxHexLineBytes, r.size());
}

void test_hex_long_comment_does_not_overflow() {
  HexLineReader r;
  const std::string comment(bsnfw::kMaxHexLine * 3, 'x');
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "A5 # " + comment + "\n"));
  TEST_ASSERT_EQUAL_UINT(1, r.size());
}

void test_hex_frame_split_across_lines_keeps_bytes_in_order() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "A5 01 10 00 02\n"));
  TEST_ASSERT_EQUAL_UINT(5, r.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kSetThreshold400, r.bytes(), 5);
  TEST_ASSERT_EQUAL(HexEvent::Bytes, feed_all(r, "00 90 01 89 B6\n"));
  TEST_ASSERT_EQUAL_UINT(5, r.size());
  TEST_ASSERT_EQUAL_UINT8_ARRAY(kSetThreshold400 + 5, r.bytes(), 5);
}

void test_hex_line_without_newline_yields_nothing_yet() {
  HexLineReader r;
  TEST_ASSERT_EQUAL(HexEvent::None, feed_all(r, "A5 01"));
  TEST_ASSERT_EQUAL(HexEvent::Bytes, r.feed('\n'));
  TEST_ASSERT_EQUAL_UINT(2, r.size());
}

void test_format_hex_line_with_decoded_comment() {
  char out[bsnfw::kMaxHexOut];
  const std::size_t n = bsnfw::format_hex_line(kSetThreshold400, sizeof kSetThreshold400, out, sizeof out);
  const char* expected = "> A50110000200900189B6  # CMD SET_THRESHOLD seq=0 value=400ppm crc=OK";
  TEST_ASSERT_EQUAL_STRING(expected, out);
  TEST_ASSERT_EQUAL_UINT(std::strlen(expected), n);
}

void test_format_hex_line_undecodable() {
  const std::uint8_t junk[] = {0x01, 0x02};
  char out[64];
  bsnfw::format_hex_line(junk, sizeof junk, out, sizeof out);
  TEST_ASSERT_EQUAL_STRING("> 0102  # undecodable", out);
}

void test_format_hex_line_truncates_to_capacity() {
  char out[10];
  const std::size_t n = bsnfw::format_hex_line(kSetThreshold400, sizeof kSetThreshold400, out, sizeof out);
  TEST_ASSERT_EQUAL_UINT(9, n);
  TEST_ASSERT_EQUAL_STRING("> A501100", out);
  TEST_ASSERT_EQUAL_UINT(0, bsnfw::format_hex_line(kSetThreshold400, sizeof kSetThreshold400, nullptr, 0));
}

void test_format_hex_line_longest_frame_fits() {
  // A 502-byte LOG_CHUNK payload is the largest line the core formats.
  std::uint8_t frame[bsn::kMaxFrameSize];
  std::uint8_t payload[bsn::kMaxPayload] = {};
  payload[0] = 0x0A;
  const bsn::EncodeResult enc = bsn::encode_frame(0x20, 7, payload, bsn::kMaxPayload, frame, sizeof frame);
  TEST_ASSERT_EQUAL(bsn::EncodeStatus::Ok, enc.status);
  static char out[bsnfw::kMaxHexOut];
  const std::size_t n = bsnfw::format_hex_line(frame, enc.size, out, sizeof out);
  TEST_ASSERT_TRUE(n < sizeof out - 1);
  TEST_ASSERT_EQUAL_CHAR('\0', out[n]);
}

void test_adc_to_ppm_bounds() {
  TEST_ASSERT_EQUAL_UINT16(0, bsnfw::adc_to_ppm(0));
  TEST_ASSERT_EQUAL_UINT16(1000, bsnfw::adc_to_ppm(4095));
  TEST_ASSERT_EQUAL_UINT16(0, bsnfw::adc_to_ppm(-5));
  TEST_ASSERT_EQUAL_UINT16(1000, bsnfw::adc_to_ppm(5000));
}

void test_adc_to_ppm_rounding() {
  TEST_ASSERT_EQUAL_UINT16(0, bsnfw::adc_to_ppm(2));       // 0.488 -> 0
  TEST_ASSERT_EQUAL_UINT16(1, bsnfw::adc_to_ppm(3));       // 0.733 -> 1
  TEST_ASSERT_EQUAL_UINT16(500, bsnfw::adc_to_ppm(2048));  // 500.12 -> 500
  TEST_ASSERT_EQUAL_UINT16(300, bsnfw::adc_to_ppm(1229));  // 300.12 -> 300
  TEST_ASSERT_EQUAL_UINT16(999, bsnfw::adc_to_ppm(4092));  // 999.27 -> 999
}

void test_adc_to_ppm_is_monotonic() {
  std::uint16_t prev = 0;
  for (int raw = 0; raw <= 4095; ++raw) {
    const std::uint16_t ppm = bsnfw::adc_to_ppm(raw);
    TEST_ASSERT_TRUE(ppm >= prev);
    TEST_ASSERT_TRUE(ppm <= 1000);
    prev = ppm;
  }
}

void test_route_frame_by_type() {
  const auto route = [](std::uint8_t type) {
    const std::uint8_t frame[] = {0xA5, 0x01, type, 0x00};
    return bsnfw::route_frame(frame, sizeof frame);
  };
  TEST_ASSERT_EQUAL(bsnfw::Route::Telemetry, route(0x01));
  TEST_ASSERT_EQUAL(bsnfw::Route::Status, route(0x02));
  TEST_ASSERT_EQUAL(bsnfw::Route::Response, route(0x7E));
  TEST_ASSERT_EQUAL(bsnfw::Route::Response, route(0x7F));
  TEST_ASSERT_EQUAL(bsnfw::Route::Response, route(0x20));
  TEST_ASSERT_EQUAL(bsnfw::Route::None, route(0x10));
  TEST_ASSERT_EQUAL(bsnfw::Route::None, route(0x55));
  const std::uint8_t shorty[] = {0xA5, 0x01};
  TEST_ASSERT_EQUAL(bsnfw::Route::None, bsnfw::route_frame(shorty, sizeof shorty));
  TEST_ASSERT_EQUAL(bsnfw::Route::None, bsnfw::route_frame(nullptr, 0));
}

void test_outputs_mirror_each_state() {
  FakeClock clock;
  bsn::EventLog log;
  bsn::SensorMachine sensor(clock, log);  // threshold 300, warm-up 10 s, auto-vent 2 s, cooldown 30 s

  TEST_ASSERT_EQUAL(bsn::SensorState::Idle, sensor.state());
  TEST_ASSERT_TRUE((bsnfw::mirror(sensor) == bsnfw::Outputs{false, false}));

  clock.now = 10'000;
  sensor.update(100);
  TEST_ASSERT_EQUAL(bsn::SensorState::Monitoring, sensor.state());
  TEST_ASSERT_TRUE((bsnfw::mirror(sensor) == bsnfw::Outputs{false, false}));

  sensor.update(1000);
  TEST_ASSERT_EQUAL(bsn::SensorState::Alarm, sensor.state());
  TEST_ASSERT_TRUE((bsnfw::mirror(sensor) == bsnfw::Outputs{true, false}));

  TEST_ASSERT_EQUAL(bsn::CommandResult::Accepted, sensor.silence_alarm());
  TEST_ASSERT_TRUE((bsnfw::mirror(sensor) == bsnfw::Outputs{false, false}));
}

void test_outputs_mirror_venting_and_cooldown() {
  FakeClock clock;
  bsn::EventLog log;
  bsn::SensorMachine sensor(clock, log);
  clock.now = 10'000;
  sensor.update(100);
  sensor.update(1000);  // ALARM

  clock.now += 2'000;
  sensor.tick();
  TEST_ASSERT_EQUAL(bsn::SensorState::Venting, sensor.state());
  TEST_ASSERT_TRUE((bsnfw::mirror(sensor) == bsnfw::Outputs{true, true}));

  sensor.update(0);
  TEST_ASSERT_EQUAL(bsn::SensorState::Cooldown, sensor.state());
  TEST_ASSERT_TRUE((bsnfw::mirror(sensor) == bsnfw::Outputs{false, true}));

  clock.now += 30'000;
  sensor.tick();
  TEST_ASSERT_EQUAL(bsn::SensorState::Monitoring, sensor.state());
  TEST_ASSERT_TRUE((bsnfw::mirror(sensor) == bsnfw::Outputs{false, false}));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_hex_valid_line);
  RUN_TEST(test_hex_separators_prefix_and_case);
  RUN_TEST(test_hex_cr_only_ends_a_line);
  RUN_TEST(test_hex_device_output_line_can_be_pasted_back);
  RUN_TEST(test_hex_comment_is_ignored);
  RUN_TEST(test_hex_blank_and_comment_only_lines_yield_nothing);
  RUN_TEST(test_hex_odd_digit_count_is_rejected);
  RUN_TEST(test_hex_invalid_character_is_rejected_whole_line);
  RUN_TEST(test_hex_bare_prefix_is_rejected);
  RUN_TEST(test_hex_recovers_after_error);
  RUN_TEST(test_hex_too_long_line_is_rejected_and_reader_resets);
  RUN_TEST(test_hex_line_of_exact_max_length_is_accepted);
  RUN_TEST(test_hex_long_comment_does_not_overflow);
  RUN_TEST(test_hex_frame_split_across_lines_keeps_bytes_in_order);
  RUN_TEST(test_hex_line_without_newline_yields_nothing_yet);
  RUN_TEST(test_format_hex_line_with_decoded_comment);
  RUN_TEST(test_format_hex_line_undecodable);
  RUN_TEST(test_format_hex_line_truncates_to_capacity);
  RUN_TEST(test_format_hex_line_longest_frame_fits);
  RUN_TEST(test_adc_to_ppm_bounds);
  RUN_TEST(test_adc_to_ppm_rounding);
  RUN_TEST(test_adc_to_ppm_is_monotonic);
  RUN_TEST(test_route_frame_by_type);
  RUN_TEST(test_outputs_mirror_each_state);
  RUN_TEST(test_outputs_mirror_venting_and_cooldown);
  return UNITY_END();
}
