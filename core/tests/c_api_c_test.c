/* Plain C99 smoke test of the C API: set_threshold from client to device. */
#include <stdio.h>
#include <string.h>

#include "bsn/c_api.h"

#define MAX_PKT 16

typedef struct packet {
  uint8_t data[600];
  size_t len;
} packet;

typedef struct queue {
  packet pkts[MAX_PKT];
  int count;
} queue;

typedef struct rig {
  uint32_t now;
  queue to_device;
  queue to_client;
  int outcomes;
  int delivered;
} rig;

static bool push(queue* q, const uint8_t* d, size_t n) {
  if (q->count >= MAX_PKT || n > sizeof q->pkts[0].data) return false;
  memcpy(q->pkts[q->count].data, d, n);
  q->pkts[q->count].len = n;
  q->count++;
  return true;
}

/* Both directions share one context; the callbacks know which queue to use. */
static bool cli_write(void* ctx, const uint8_t* d, size_t n) { return push(&((rig*)ctx)->to_device, d, n); }
static bool dev_write(void* ctx, const uint8_t* d, size_t n) { return push(&((rig*)ctx)->to_client, d, n); }
static uint32_t now_fn(void* ctx) { return ((rig*)ctx)->now; }
static void on_outcome(void* ctx, uint8_t seq, bool delivered, uint8_t result) {
  rig* r = (rig*)ctx;
  (void)seq;
  r->outcomes++;
  if (delivered && result == BSN_RESULT_OK) r->delivered++;
}

static int fail(const char* what) {
  fprintf(stderr, "FAIL: %s\n", what);
  return 1;
}

int main(void) {
  static rig r;
  bsn_device_config cfg;
  bsn_client_callbacks cb;
  bsn_device* dev;
  bsn_client* cli;
  bsn_device_state st;
  uint8_t seq = 0;
  int i, k;

  memset(&r, 0, sizeof r);
  bsn_device_config_default(&cfg);
  cfg.timeout_ms = 100;
  dev = bsn_device_create(&cfg, dev_write, now_fn, &r);
  memset(&cb, 0, sizeof cb);
  cb.ctx = &r;
  cb.write = cli_write;
  cb.now = now_fn;
  cb.on_command_outcome = on_outcome;
  cli = bsn_client_create(&cb, 100, 3);
  if (dev == NULL || cli == NULL) return fail("create");

  if (strcmp(bsn_ack_result_name(BSN_RESULT_REJECTED_STATE), "REJECTED_STATE") != 0) return fail("result name");
  if (bsn_client_set_threshold(cli, 400, &seq) != BSN_OK) return fail("set_threshold");

  for (i = 0; i < 20; i++) {
    r.now++;
    bsn_device_poll(dev);
    bsn_client_poll(cli);
    while (r.to_device.count > 0 || r.to_client.count > 0) {
      queue a = r.to_device;
      queue b = r.to_client;
      r.to_device.count = 0;
      r.to_client.count = 0;
      for (k = 0; k < a.count; k++) bsn_device_on_bytes(dev, a.pkts[k].data, a.pkts[k].len);
      for (k = 0; k < b.count; k++) bsn_client_on_bytes(cli, b.pkts[k].data, b.pkts[k].len);
    }
  }

  if (bsn_device_get_state(dev, &st) != BSN_OK) return fail("get_state");
  if (st.threshold_ppm != 400) return fail("threshold not applied");
  if (r.outcomes != 1 || r.delivered != 1) return fail("outcome");
  if (strcmp(bsn_version(), "0.7.0") != 0) return fail("version");
  if (bsn_crc16(NULL, 0) != 0xFFFF) return fail("crc16");
  if (bsn_client_poll(NULL) != BSN_ERR_NULL) return fail("null client");

  {
    bsn_conn* conn = bsn_conn_create();
    bsn_conn_info info;
    bsn_log_record rec;
    uint8_t act = 0;
    const uint8_t log[8] = {1, 0, 0, 0, 1, 2, 0x2C, 0x01};
    if (conn == NULL) return fail("conn create");
    if (bsn_conn_handle_event(conn, BSN_CONN_USER_CONNECT, 0, &act) != BSN_OK) return fail("conn event");
    if (act != BSN_ACT_START_SCAN) return fail("conn action");
    if (bsn_conn_poll(conn, 10001u, &act) != BSN_OK || act != BSN_ACT_STOP_SCAN) return fail("conn poll");
    if (bsn_conn_get_info(conn, 10001u, &info) != BSN_OK || info.state != 0) return fail("conn info");
    if (strcmp(bsn_conn_state_name(info.state), "IDLE") != 0) return fail("conn state name");
    bsn_conn_destroy(conn);
    if (bsn_log_record_count(sizeof log) != 1) return fail("log count");
    if (bsn_log_record_at(log, sizeof log, 0, &rec) != BSN_OK || rec.ppm != 300 || rec.uptime_s != 1)
      return fail("log record");
    if (strcmp(bsn_sensor_state_name(rec.to_state), "ALARM") != 0) return fail("sensor state name");
  }

  bsn_client_destroy(cli);
  bsn_device_destroy(dev);
  return 0;
}
