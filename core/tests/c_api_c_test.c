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
static void on_outcome(void* ctx, uint8_t seq, bool delivered) {
  rig* r = (rig*)ctx;
  (void)seq;
  r->outcomes++;
  if (delivered) r->delivered++;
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
  if (strcmp(bsn_version(), "0.4.0") != 0) return fail("version");
  if (bsn_crc16(NULL, 0) != 0xFFFF) return fail("crc16");
  if (bsn_client_poll(NULL) != BSN_ERR_NULL) return fail("null client");

  bsn_client_destroy(cli);
  bsn_device_destroy(dev);
  return 0;
}
