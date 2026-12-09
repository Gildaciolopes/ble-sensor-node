// C API: device <-> client over callbacks, busy handling and NULL safety (spec 004 US2).
#include "bsn/c_api.h"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "bsn/messages.hpp"

namespace {

using Packet = std::vector<std::uint8_t>;

struct Rig {
  std::uint32_t now = 0;
  std::vector<Packet> to_client;  // device -> client
  std::vector<Packet> to_device;  // client -> device
  bsn_device* dev = nullptr;
  bsn_client* cli = nullptr;

  // client-side observations
  int telemetry_count = 0;
  std::uint8_t last_state = 0;
  std::uint16_t last_ppm = 0;
  int status_count = 0;
  std::uint16_t status_threshold = 0;
  std::vector<std::pair<std::uint8_t, bool>> outcomes;
  std::vector<std::uint8_t> results;  // ACK result per outcome (BSN_RESULT_*)
  int log_count = 0;
  bsn_log_result log_result = BSN_LOG_FAILED;
  Packet log_bytes;
  bool drop_log_chunks = false;  // simulates a device whose LOG_CHUNKs never arrive

  static bool dev_write(void* c, const std::uint8_t* d, std::size_t n) {
    Rig* r = static_cast<Rig*>(c);
    if (r->drop_log_chunks && n > 2 && d[2] == 0x20) return true;
    r->to_client.emplace_back(d, d + n);
    return true;
  }
  static bool cli_write(void* c, const std::uint8_t* d, std::size_t n) {
    static_cast<Rig*>(c)->to_device.emplace_back(d, d + n);
    return true;
  }
  static std::uint32_t clock_now(void* c) { return static_cast<Rig*>(c)->now; }
  static void on_telemetry(void* c, std::uint8_t, std::uint16_t ppm, std::uint8_t state, std::uint32_t) {
    Rig* r = static_cast<Rig*>(c);
    ++r->telemetry_count;
    r->last_ppm = ppm;
    r->last_state = state;
  }
  static void on_status(void* c, std::uint16_t, std::uint16_t threshold, bool) {
    Rig* r = static_cast<Rig*>(c);
    ++r->status_count;
    r->status_threshold = threshold;
  }
  static void on_outcome(void* c, std::uint8_t seq, bool delivered, std::uint8_t result) {
    static_cast<Rig*>(c)->outcomes.emplace_back(seq, delivered);
    static_cast<Rig*>(c)->results.push_back(result);
  }
  static void on_log(void* c, bsn_log_result res, const std::uint8_t* d, std::size_t n) {
    Rig* r = static_cast<Rig*>(c);
    ++r->log_count;
    r->log_result = res;
    r->log_bytes.assign(d, d + n);
  }

  Rig() {
    bsn_device_config cfg;
    bsn_device_config_default(&cfg);
    cfg.warmup_ms = 1'000;
    cfg.auto_vent_ms = 60'000;
    cfg.cooldown_ms = 3'000;
    cfg.timeout_ms = 100;
    cfg.max_retries = 12;
    dev = bsn_device_create(&cfg, dev_write, clock_now, this);
    bsn_client_callbacks cb{};
    cb.ctx = this;
    cb.write = cli_write;
    cb.now = clock_now;
    cb.on_telemetry = on_telemetry;
    cb.on_status = on_status;
    cb.on_command_outcome = on_outcome;
    cb.on_log = on_log;
    cli = bsn_client_create(&cb, 100, 12);
  }
  ~Rig() {
    bsn_client_destroy(cli);
    bsn_device_destroy(dev);
  }
  Rig(const Rig&) = delete;
  Rig& operator=(const Rig&) = delete;

  void deliver() {
    while (!to_client.empty() || !to_device.empty()) {
      std::vector<Packet> a;
      a.swap(to_device);
      for (const Packet& p : a) EXPECT_EQ(bsn_device_on_bytes(dev, p.data(), p.size()), BSN_OK);
      std::vector<Packet> b;
      b.swap(to_client);
      for (const Packet& p : b) EXPECT_EQ(bsn_client_on_bytes(cli, p.data(), p.size()), BSN_OK);
    }
  }
  void run(std::uint32_t ms) {
    for (std::uint32_t i = 0; i < ms; ++i) {
      ++now;
      bsn_device_poll(dev);
      bsn_client_poll(cli);
      deliver();
    }
  }
  bsn_device_state state() const {
    bsn_device_state s{};
    EXPECT_EQ(bsn_device_get_state(dev, &s), BSN_OK);
    return s;
  }
};

TEST(CApi, VersionCrcAndDefaults) {
  EXPECT_STREQ(bsn_version(), "0.7.0");
  const std::uint8_t msg[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
  EXPECT_EQ(bsn_crc16(msg, sizeof msg), 0x29B1U);
  EXPECT_EQ(bsn_crc16(nullptr, 0), 0xFFFFU);
  bsn_device_config cfg{};
  bsn_device_config_default(&cfg);
  EXPECT_EQ(cfg.threshold_ppm, 300U);
  EXPECT_EQ(cfg.hysteresis_ppm, 50U);
  EXPECT_EQ(cfg.warmup_ms, 10'000U);
  EXPECT_EQ(cfg.telemetry_ms, 1'000U);
  EXPECT_EQ(cfg.timeout_ms, 500U);
  EXPECT_EQ(cfg.max_retries, 5U);
  EXPECT_EQ(cfg.fw_version, 1U);
}

TEST(CApi, SetThresholdIsDeliveredAndApplied) {
  Rig r;
  ASSERT_NE(r.dev, nullptr);
  ASSERT_NE(r.cli, nullptr);
  std::uint8_t seq = 99;
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 400, &seq), BSN_OK);
  EXPECT_EQ(seq, 0U);
  r.deliver();
  r.run(5);
  ASSERT_EQ(r.outcomes.size(), 1U);
  EXPECT_EQ(r.outcomes[0].first, seq);
  EXPECT_TRUE(r.outcomes[0].second);
  EXPECT_EQ(r.state().threshold_ppm, 400U);
}

TEST(CApi, StatusReachesClient) {
  Rig r;
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 400, nullptr), BSN_OK);
  r.run(5);
  EXPECT_EQ(bsn_device_send_status(r.dev), BSN_OK);
  r.deliver();
  EXPECT_EQ(r.status_count, 1);
  EXPECT_EQ(r.status_threshold, 400U);
}

TEST(CApi, AlarmShowsInTelemetry) {
  Rig r;
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 400, nullptr), BSN_OK);
  r.run(1'100);  // past warm-up
  EXPECT_EQ(bsn_device_set_reading(r.dev, 500), BSN_OK);
  r.run(1'100);
  EXPECT_GT(r.telemetry_count, 0);
  EXPECT_EQ(r.last_ppm, 500U);
  EXPECT_EQ(r.last_state, 2U);  // ALARM
  const bsn_device_state s = r.state();
  EXPECT_EQ(s.state, 2U);
  EXPECT_TRUE(s.buzzer_on);
  EXPECT_EQ(s.ppm, 500U);
}

TEST(CApi, LogTransferCompletesAndRepeats) {
  Rig r;
  r.run(1'100);
  EXPECT_EQ(bsn_device_set_reading(r.dev, 500), BSN_OK);
  r.run(50);
  const std::uint32_t records = r.state().log_records;
  ASSERT_GE(records, 2U);

  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);
  r.run(200);
  ASSERT_EQ(r.log_count, 1);
  EXPECT_EQ(r.log_result, BSN_LOG_COMPLETE);
  EXPECT_EQ(r.log_bytes.size(), static_cast<std::size_t>(records) * 8U);
  const Packet first = r.log_bytes;
  EXPECT_FALSE(r.state().log_transfer_active);

  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);
  r.run(200);
  ASSERT_EQ(r.log_count, 2);
  EXPECT_EQ(r.log_result, BSN_LOG_COMPLETE);
  EXPECT_EQ(r.log_bytes, first);
}

TEST(CApi, BusyWhileCommandInFlightOrLogInProgress) {
  Rig r;
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 400, nullptr), BSN_OK);
  EXPECT_EQ(bsn_client_set_fan(r.cli, true, nullptr), BSN_ERR_BUSY);
  EXPECT_EQ(bsn_client_silence_alarm(r.cli, nullptr), BSN_ERR_BUSY);
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_ERR_BUSY);
  r.run(5);
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_ERR_BUSY);
  r.run(200);
  EXPECT_EQ(r.log_count, 1);
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);
}

TEST(CApi, LogDownloadFailsWhenChunksStopArriving) {
  Rig r;  // client timeout 100 ms, 12 retries -> gives up after 14 * 100 ms without a chunk
  r.drop_log_chunks = true;
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);
  r.run(1'390);
  EXPECT_EQ(r.log_count, 0);
  ASSERT_EQ(r.outcomes.size(), 1U);
  EXPECT_TRUE(r.outcomes[0].second);  // GET_LOG itself was ACKed
  r.run(20);
  ASSERT_EQ(r.log_count, 1);
  EXPECT_EQ(r.log_result, BSN_LOG_FAILED);
  r.drop_log_chunks = false;
  r.run(1'000);  // let the device abandon its transfer
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);
  r.run(200);
  ASSERT_EQ(r.log_count, 2);
  EXPECT_EQ(r.log_result, BSN_LOG_COMPLETE);
}

TEST(CApi, LinkLostDuringLogReportsFailedOnce) {
  Rig r;
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);
  EXPECT_EQ(bsn_client_link_lost(r.cli), BSN_OK);
  EXPECT_EQ(bsn_client_reset(r.cli), BSN_OK);
  EXPECT_EQ(r.log_count, 1);
  EXPECT_EQ(r.log_result, BSN_LOG_FAILED);
  EXPECT_TRUE(r.log_bytes.empty());
}

TEST(CApi, InvalidThresholdIsRejectedByDevice) {
  Rig r;
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 10, nullptr), BSN_OK);  // <= hysteresis
  r.run(5);
  EXPECT_EQ(r.state().threshold_ppm, 300U);
  EXPECT_EQ(r.state().rejected_commands, 1U);
}

TEST(CApi, NullArgumentsAreRejectedWithoutCrash) {
  bsn_device_destroy(nullptr);
  bsn_client_destroy(nullptr);
  bsn_device_config_default(nullptr);

  Rig r;
  const std::uint8_t b[1] = {0};
  bsn_device_state ds{};
  EXPECT_EQ(bsn_device_on_bytes(nullptr, b, 1), BSN_ERR_NULL);
  EXPECT_EQ(bsn_device_on_bytes(r.dev, nullptr, 1), BSN_ERR_NULL);
  EXPECT_EQ(bsn_device_on_bytes(r.dev, nullptr, 0), BSN_OK);
  EXPECT_EQ(bsn_device_set_reading(nullptr, 1), BSN_ERR_NULL);
  EXPECT_EQ(bsn_device_poll(nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_device_set_att_mtu(nullptr, 23), BSN_ERR_NULL);
  EXPECT_EQ(bsn_device_on_disconnect(nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_device_send_status(nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_device_get_state(nullptr, &ds), BSN_ERR_NULL);
  EXPECT_EQ(bsn_device_get_state(r.dev, nullptr), BSN_ERR_NULL);

  EXPECT_EQ(bsn_client_on_bytes(nullptr, b, 1), BSN_ERR_NULL);
  EXPECT_EQ(bsn_client_on_bytes(r.cli, nullptr, 1), BSN_ERR_NULL);
  EXPECT_EQ(bsn_client_on_bytes(r.cli, nullptr, 0), BSN_OK);
  EXPECT_EQ(bsn_client_poll(nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_client_reset(nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_client_link_lost(nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_client_set_threshold(nullptr, 400, nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_client_set_fan(nullptr, true, nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_client_silence_alarm(nullptr, nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_client_request_log(nullptr, nullptr), BSN_ERR_NULL);
}

TEST(CApi, CreateWithMissingCallbacksReturnsNull) {
  EXPECT_EQ(bsn_client_create(nullptr, 100, 3), nullptr);
  bsn_client_callbacks cb{};
  EXPECT_EQ(bsn_client_create(&cb, 100, 3), nullptr);
  cb.write = Rig::cli_write;
  EXPECT_EQ(bsn_client_create(&cb, 100, 3), nullptr);  // now missing
  EXPECT_EQ(bsn_device_create(nullptr, nullptr, nullptr, nullptr), nullptr);
  EXPECT_EQ(bsn_device_create(nullptr, Rig::dev_write, nullptr, nullptr), nullptr);
  EXPECT_EQ(bsn_device_create(nullptr, nullptr, Rig::clock_now, nullptr), nullptr);
}

TEST(CApi, ClientWithoutEventCallbacksWorks) {
  Rig r;
  bsn_client_callbacks cb{};
  cb.ctx = &r;
  cb.write = Rig::cli_write;
  cb.now = Rig::clock_now;
  bsn_client* c = bsn_client_create(&cb, 100, 3);
  ASSERT_NE(c, nullptr);
  const std::uint8_t junk[] = {0xA5, 1, 2, 3};
  EXPECT_EQ(bsn_client_on_bytes(c, junk, sizeof junk), BSN_OK);
  EXPECT_EQ(bsn_client_request_log(c, nullptr), BSN_OK);
  EXPECT_EQ(bsn_client_link_lost(c), BSN_OK);
  bsn_client_destroy(c);
}

TEST(CApi, DeviceDefaultConfigAndDisconnect) {
  Rig r;
  bsn_device* d = bsn_device_create(nullptr, Rig::dev_write, Rig::clock_now, &r);
  ASSERT_NE(d, nullptr);
  bsn_device_state s{};
  EXPECT_EQ(bsn_device_get_state(d, &s), BSN_OK);
  EXPECT_EQ(s.state, 0U);
  EXPECT_EQ(s.threshold_ppm, 300U);
  EXPECT_EQ(bsn_device_set_att_mtu(d, 23), BSN_OK);
  EXPECT_EQ(bsn_device_on_disconnect(d), BSN_OK);
  bsn_device_destroy(d);
}

TEST(CApi, FormatFrameMatchesCliLine) {
  const std::uint8_t frame[] = {0xA5, 0x01, 0x10, 0x0C, 0x02, 0x00, 0x5E, 0x01, 0xF9, 0x08};
  char line[128];
  const std::size_t n = bsn_format_frame(frame, sizeof frame, line, sizeof line);
  EXPECT_STREQ(line, "CMD SET_THRESHOLD seq=12 value=350ppm crc=OK");
  EXPECT_EQ(n, std::strlen(line));
  char tiny[4];
  EXPECT_EQ(bsn_format_frame(frame, sizeof frame, tiny, sizeof tiny), n);
  EXPECT_STREQ(tiny, "CMD");
  EXPECT_EQ(bsn_format_frame(frame, sizeof frame, nullptr, 0), n);
  EXPECT_EQ(bsn_format_frame(frame, sizeof frame - 1, line, sizeof line), 0U);
  EXPECT_EQ(bsn_format_frame(nullptr, 10, line, sizeof line), 0U);
}

}  // namespace

namespace {

int bit_diff(const Packet& a, const Packet& b) {
  if (a.size() != b.size()) return -1;
  int n = 0;
  for (std::size_t i = 0; i < a.size(); ++i) {
    unsigned x = static_cast<unsigned>(a[i] ^ b[i]);
    while (x != 0U) {
      n += static_cast<int>(x & 1U);
      x >>= 1U;
    }
  }
  return n;
}

bsn_fault_stats fault_stats(const bsn_device* d) {
  bsn_fault_stats s{};
  EXPECT_EQ(bsn_device_get_fault_stats(d, &s), BSN_OK);
  return s;
}

TEST(CApi, ConnNullSafety) {
  bsn_conn_info info{};
  std::uint8_t act = 0xAA;
  EXPECT_EQ(bsn_conn_handle_event(nullptr, BSN_CONN_USER_CONNECT, 0, &act), BSN_ERR_NULL);
  EXPECT_EQ(bsn_conn_poll(nullptr, 0, &act), BSN_ERR_NULL);
  EXPECT_EQ(bsn_conn_get_info(nullptr, 0, &info), BSN_ERR_NULL);
  bsn_conn* c = bsn_conn_create();
  ASSERT_NE(c, nullptr);
  EXPECT_EQ(bsn_conn_get_info(c, 0, nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_conn_handle_event(c, BSN_CONN_USER_CONNECT, 0, nullptr), BSN_OK);  // actions optional
  EXPECT_EQ(bsn_conn_poll(c, 0, nullptr), BSN_OK);
  EXPECT_EQ(bsn_conn_handle_event(c, static_cast<bsn_conn_event>(99), 0, &act), BSN_ERR_INVALID);
  bsn_conn_destroy(c);
  bsn_conn_destroy(nullptr);
}

TEST(CApi, LogRecordAndNameNullSafety) {
  bsn_log_record rec{};
  const std::uint8_t data[8] = {};
  EXPECT_EQ(bsn_log_record_at(nullptr, 8, 0, &rec), BSN_ERR_NULL);
  EXPECT_EQ(bsn_log_record_at(data, 8, 0, nullptr), BSN_ERR_NULL);
  EXPECT_EQ(bsn_log_record_at(data, 8, 1, &rec), BSN_ERR_INVALID);
  EXPECT_EQ(bsn_log_record_count(0), 0U);
  EXPECT_EQ(bsn_log_record_count(23), 2U);
  EXPECT_STREQ(bsn_conn_state_name(200), "?");
  EXPECT_STREQ(bsn_sensor_state_name(200), "?");
}

TEST(CApi, LogRecordDecodes) {
  const std::uint8_t data[16] = {0x04, 0x03, 0x02, 0x01, 1, 2, 0x0B, 0x0A,  //
                                 0x05, 0x00, 0x00, 0x00, 3, 4, 0x2C, 0x01};
  bsn_log_record rec{};
  ASSERT_EQ(bsn_log_record_count(sizeof data), 2U);
  ASSERT_EQ(bsn_log_record_at(data, sizeof data, 0, &rec), BSN_OK);
  EXPECT_EQ(rec.uptime_s, 0x01020304U);
  EXPECT_EQ(rec.from_state, 1);
  EXPECT_EQ(rec.to_state, 2);
  EXPECT_EQ(rec.ppm, 0x0A0BU);
  ASSERT_EQ(bsn_log_record_at(data, sizeof data, 1, &rec), BSN_OK);
  EXPECT_EQ(rec.ppm, 300U);
  std::uint8_t bad[8] = {0, 0, 0, 0, 9, 0, 0, 0};
  EXPECT_EQ(bsn_log_record_at(bad, sizeof bad, 0, &rec), BSN_ERR_INVALID);
  const char* const names[] = {"IDLE", "MONITORING", "ALARM", "VENTING", "COOLDOWN"};
  for (std::uint8_t i = 0; i < 5; ++i) EXPECT_STREQ(bsn_sensor_state_name(i), names[i]);
}

TEST(CApi, ConnScriptedReconnect) {
  bsn_conn* c = bsn_conn_create();
  ASSERT_NE(c, nullptr);
  std::uint32_t now = 100;
  std::uint8_t act = 0;
  bsn_conn_info info{};
  auto ev = [&](bsn_conn_event e) { ASSERT_EQ(bsn_conn_handle_event(c, e, now, &act), BSN_OK); };
  auto state = [&]() {
    EXPECT_EQ(bsn_conn_get_info(c, now, &info), BSN_OK);
    return std::string(bsn_conn_state_name(info.state));
  };
  EXPECT_EQ(state(), "IDLE");
  ev(BSN_CONN_USER_CONNECT);
  EXPECT_EQ(act, BSN_ACT_START_SCAN);
  EXPECT_EQ(state(), "SCANNING");
  ev(BSN_CONN_DEVICE_FOUND);
  EXPECT_EQ(act, BSN_ACT_STOP_SCAN | BSN_ACT_CONNECT);
  ev(BSN_CONN_CONNECTED);
  EXPECT_EQ(act, BSN_ACT_DISCOVER);
  EXPECT_EQ(state(), "DISCOVERING");
  ev(BSN_CONN_DISCOVERY_DONE);
  EXPECT_EQ(act, BSN_ACT_RESET_SESSION);
  EXPECT_EQ(state(), "READY");
  ev(BSN_CONN_LINK_LOST);
  EXPECT_EQ(act, BSN_ACT_LINK_DOWN);
  EXPECT_EQ(state(), "RECONNECT_WAIT");
  EXPECT_EQ(info.attempt, 1U);
  EXPECT_EQ(info.retry_in_ms, 1'000U);
  now += 400;
  ASSERT_EQ(bsn_conn_poll(c, now, &act), BSN_OK);
  EXPECT_EQ(act, 0U);
  EXPECT_EQ(state(), "RECONNECT_WAIT");
  EXPECT_EQ(info.retry_in_ms, 600U);
  now += 600;
  ASSERT_EQ(bsn_conn_poll(c, now, &act), BSN_OK);
  EXPECT_EQ(act, BSN_ACT_START_SCAN);
  ev(BSN_CONN_DEVICE_FOUND);
  ev(BSN_CONN_CONNECTED);
  ev(BSN_CONN_DISCOVERY_DONE);
  EXPECT_EQ(state(), "READY");
  EXPECT_EQ(info.attempt, 0U);
  ev(BSN_CONN_USER_CONNECT);  // rejected in READY
  EXPECT_EQ(act, 0U);
  EXPECT_EQ(state(), "READY");
  EXPECT_EQ(info.rejected_events, 1U);
  ev(BSN_CONN_BLUETOOTH_OFF);
  EXPECT_EQ(act, BSN_ACT_LINK_DOWN);
  EXPECT_EQ(state(), "IDLE");
  bsn_conn_destroy(c);
}

}  // namespace

TEST(CApiFaults, OutgoingDropWritesNothing) {
  Rig r;
  const bsn_faults f = {1'000'000, 0, 0, 1};
  ASSERT_EQ(bsn_device_set_faults(r.dev, &f), BSN_OK);
  EXPECT_EQ(bsn_device_send_status(r.dev), BSN_OK);
  r.run(2'000);
  EXPECT_TRUE(r.to_client.empty());
  EXPECT_EQ(r.telemetry_count, 0);
  EXPECT_GT(fault_stats(r.dev).out_dropped, 0U);
  EXPECT_EQ(fault_stats(r.dev).out_corrupted, 0U);
}

TEST(CApiFaults, OutgoingCorruptFlipsExactlyOneBit) {
  Rig clean;
  Rig bad;
  const bsn_faults f = {0, 1'000'000, 0, 9};
  ASSERT_EQ(bsn_device_set_faults(bad.dev, &f), BSN_OK);
  bsn_device_send_status(clean.dev);
  bsn_device_send_status(bad.dev);
  ASSERT_EQ(clean.to_client.size(), 1U);
  ASSERT_EQ(bad.to_client.size(), 1U);
  EXPECT_EQ(bit_diff(clean.to_client[0], bad.to_client[0]), 1);
  EXPECT_EQ(fault_stats(bad.dev).out_corrupted, 1U);
}

TEST(CApiFaults, OutgoingDuplicateWritesTwoIdenticalPackets) {
  Rig r;
  const bsn_faults f = {0, 0, 1'000'000, 5};
  ASSERT_EQ(bsn_device_set_faults(r.dev, &f), BSN_OK);
  bsn_device_send_status(r.dev);
  ASSERT_EQ(r.to_client.size(), 2U);
  EXPECT_EQ(r.to_client[0], r.to_client[1]);
  EXPECT_EQ(fault_stats(r.dev).out_duplicated, 1U);
}

TEST(CApiFaults, IncomingDropDoesNotApplyCommand) {
  Rig r;
  const bsn_faults f = {1'000'000, 0, 0, 3};
  ASSERT_EQ(bsn_device_set_faults(r.dev, &f), BSN_OK);
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 400, nullptr), BSN_OK);
  r.deliver();
  EXPECT_EQ(r.state().threshold_ppm, 300U);
  EXPECT_EQ(r.state().frames_received, 0U);
  EXPECT_EQ(fault_stats(r.dev).in_dropped, 1U);
  EXPECT_EQ(fault_stats(r.dev).out_dropped, 0U);
}

TEST(CApiFaults, IncomingCorruptIsRejectedByCrc) {
  Rig r;
  const bsn_faults f = {0, 1'000'000, 0, 3};
  ASSERT_EQ(bsn_device_set_faults(r.dev, &f), BSN_OK);
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 400, nullptr), BSN_OK);
  r.deliver();
  EXPECT_EQ(r.state().threshold_ppm, 300U);
  EXPECT_EQ(fault_stats(r.dev).in_corrupted, 1U);
}

TEST(CApiFaults, IncomingDuplicateIsAppliedOnce) {
  Rig r;
  const bsn_faults f = {0, 0, 1'000'000, 3};
  ASSERT_EQ(bsn_device_set_faults(r.dev, &f), BSN_OK);
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 400, nullptr), BSN_OK);
  r.run(5);
  EXPECT_EQ(r.state().threshold_ppm, 400U);
  EXPECT_EQ(fault_stats(r.dev).in_duplicated, 1U);
}

TEST(CApiFaults, RecoversWhenFaultsAreCleared) {
  Rig r;
  const bsn_faults f = {1'000'000, 0, 0, 3};
  ASSERT_EQ(bsn_device_set_faults(r.dev, &f), BSN_OK);
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 400, nullptr), BSN_OK);
  r.run(150);
  EXPECT_EQ(r.state().threshold_ppm, 300U);
  ASSERT_EQ(bsn_device_set_faults(r.dev, nullptr), BSN_OK);
  EXPECT_EQ(fault_stats(r.dev).in_dropped, 0U);  // stats restart with the new settings
  r.run(1'500);
  EXPECT_EQ(r.state().threshold_ppm, 400U);
}

TEST(CApiFaults, InvalidPpmAndNullArguments) {
  Rig r;
  bsn_faults f = {1'000'001, 0, 0, 1};
  EXPECT_EQ(bsn_device_set_faults(r.dev, &f), BSN_ERR_INVALID);
  f = {0, 1'000'001, 0, 1};
  EXPECT_EQ(bsn_device_set_faults(r.dev, &f), BSN_ERR_INVALID);
  f = {0, 0, 1'000'001, 1};
  EXPECT_EQ(bsn_device_set_faults(r.dev, &f), BSN_ERR_INVALID);
  f = {1'000'000, 1'000'000, 1'000'000, 1};
  EXPECT_EQ(bsn_device_set_faults(r.dev, &f), BSN_OK);
  EXPECT_EQ(bsn_device_set_faults(nullptr, &f), BSN_ERR_NULL);
  bsn_fault_stats s{};
  EXPECT_EQ(bsn_device_get_fault_stats(nullptr, &s), BSN_ERR_NULL);
  EXPECT_EQ(bsn_device_get_fault_stats(r.dev, nullptr), BSN_ERR_NULL);
}

TEST(CApiFaults, StateCountersMove) {
  Rig r;
  EXPECT_EQ(r.state().frames_sent, 0U);
  EXPECT_EQ(r.state().frames_received, 0U);
  EXPECT_EQ(bsn_client_set_threshold(r.cli, 400, nullptr), BSN_OK);
  r.run(5);
  EXPECT_GE(r.state().frames_received, 1U);
  // Device LOG_CHUNK frames are reliable: sent counts them, and losing them forces resends.
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);
  r.run(2);
  EXPECT_GE(r.state().frames_sent, 1U);
  EXPECT_EQ(r.state().retransmissions, 0U);
  r.run(200);
  // Second transfer: lose everything the device sends right after the request arrived.
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);
  r.deliver();
  const bsn_faults f = {1'000'000, 0, 0, 1};
  ASSERT_EQ(bsn_device_set_faults(r.dev, &f), BSN_OK);
  r.run(1'000);
  EXPECT_GE(r.state().retransmissions, 1U);
}

// ---- ACK result through the client callback (F8) ----

TEST(CApi, OutcomeCarriesTheDeviceResult) {
  Rig r;
  r.run(1'100);                                                 // warm-up: MONITORING
  ASSERT_EQ(bsn_client_set_fan(r.cli, true, nullptr), BSN_OK);  // not in ALARM
  r.run(50);
  ASSERT_EQ(bsn_client_set_threshold(r.cli, 10, nullptr), BSN_OK);  // below hysteresis
  r.run(50);
  ASSERT_EQ(bsn_client_set_threshold(r.cli, 400, nullptr), BSN_OK);
  r.run(50);
  ASSERT_EQ(bsn_device_set_reading(r.dev, 600), BSN_OK);  // ALARM
  ASSERT_EQ(bsn_client_silence_alarm(r.cli, nullptr), BSN_OK);
  r.run(50);
  ASSERT_EQ(r.outcomes.size(), 4U);
  for (const auto& o : r.outcomes) EXPECT_TRUE(o.second);
  const std::vector<std::uint8_t> want{BSN_RESULT_REJECTED_STATE, BSN_RESULT_REJECTED_VALUE, BSN_RESULT_OK,
                                       BSN_RESULT_OK};
  EXPECT_EQ(r.results, want);
}

TEST(CApi, BusyLogRequestEndsTheDownloadAsFailed) {
  Rig r;
  std::uint8_t seq = 0;
  ASSERT_EQ(bsn_client_request_log(r.cli, &seq), BSN_OK);
  r.to_device.clear();  // the device answers BUSY (a transfer is already running there)
  std::array<std::uint8_t, bsn::kMaxFrameSize> buf{};
  const bsn::EncodeResult enc =
      bsn::encode_message(bsn::make_ack(seq, bsn::AckResult::Busy), seq, buf.data(), buf.size());
  ASSERT_EQ(enc.status, bsn::EncodeStatus::Ok);
  ASSERT_EQ(bsn_client_on_bytes(r.cli, buf.data(), enc.size), BSN_OK);
  ASSERT_EQ(r.results.size(), 1U);
  EXPECT_TRUE(r.outcomes[0].second);
  EXPECT_EQ(r.results[0], BSN_RESULT_BUSY);
  EXPECT_EQ(r.log_count, 1);  // finished at once, no waiting for the idle timeout
  EXPECT_EQ(r.log_result, BSN_LOG_FAILED);
  EXPECT_EQ(bsn_client_request_log(r.cli, nullptr), BSN_OK);  // a new request is allowed
}

TEST(CApi, AckResultNames) {
  EXPECT_STREQ(bsn_ack_result_name(BSN_RESULT_OK), "OK");
  EXPECT_STREQ(bsn_ack_result_name(BSN_RESULT_REJECTED_STATE), "REJECTED_STATE");
  EXPECT_STREQ(bsn_ack_result_name(BSN_RESULT_REJECTED_VALUE), "REJECTED_VALUE");
  EXPECT_STREQ(bsn_ack_result_name(BSN_RESULT_BUSY), "BUSY");
  EXPECT_STREQ(bsn_ack_result_name(4), "?");
}
