/* C API of the BLE sensor node core: the only way Swift (and C) reach the C++ core.
 * Valid C99 and C++. Every function is NULL-safe and never throws. */
#ifndef BSN_C_API_H
#define BSN_C_API_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum bsn_status {
  BSN_OK = 0,
  BSN_ERR_NULL = 1,
  BSN_ERR_BUSY = 2,
  BSN_ERR_INVALID = 3,
  BSN_ERR_NO_MEMORY = 4
} bsn_status;

const char* bsn_version(void);                       /* e.g. "0.7.0" */
uint16_t bsn_crc16(const uint8_t* data, size_t len); /* NULL with len 0 -> 0xFFFF */
/* Formats one complete frame as the bsn-decode line (docs/protocol.md, "Human-readable form").
   Returns the line length (without NUL) a big enough buffer would hold, or 0 if `frame` is not
   exactly one valid frame. Writes at most cap-1 chars plus a NUL; 1100 bytes always suffice. */
size_t bsn_format_frame(const uint8_t* frame, size_t len, char* out, size_t cap);

/* Shared callbacks */
typedef bool (*bsn_write_fn)(void* ctx, const uint8_t* data, size_t len);
typedef uint32_t (*bsn_now_fn)(void* ctx);

/* ---- device (macOS simulator) ---- */
typedef struct bsn_device bsn_device;
typedef struct bsn_device_config {
  uint16_t threshold_ppm, hysteresis_ppm;
  uint32_t warmup_ms, auto_vent_ms, cooldown_ms, telemetry_ms, timeout_ms;
  uint8_t max_retries;
  uint16_t fw_version;
} bsn_device_config;
void bsn_device_config_default(bsn_device_config* cfg);
typedef struct bsn_device_state {
  uint8_t state;
  uint16_t ppm, threshold_ppm;
  bool buzzer_on, fan_on;
  uint32_t uptime_s, log_records, rejected_commands, rejected_get_log;
  bool log_transfer_active;
  uint32_t frames_sent, retransmissions,
      frames_received; /* reliable frames sent, resends, valid frames parsed */
} bsn_device_state;
/* Seeded fault injection on the device link. ppm = parts per million (0..1,000,000). Applied to
   each outgoing write (drop, one flipped bit, or sent twice) and to each bsn_device_on_bytes call
   (treated as one packet). Setting faults restarts the random sequence and clears the stats. */
typedef struct bsn_faults {
  uint32_t drop_ppm, corrupt_ppm, duplicate_ppm;
  uint64_t seed;
} bsn_faults;
typedef struct bsn_fault_stats {
  uint32_t out_dropped, out_corrupted, out_duplicated;
  uint32_t in_dropped, in_corrupted, in_duplicated;
} bsn_fault_stats;
bsn_device* bsn_device_create(const bsn_device_config* cfg /* NULL = defaults */, bsn_write_fn write,
                              bsn_now_fn now, void* ctx);
void bsn_device_destroy(bsn_device* d);
bsn_status bsn_device_on_bytes(bsn_device* d, const uint8_t* data, size_t len);
bsn_status bsn_device_set_reading(bsn_device* d, uint16_t ppm);
bsn_status bsn_device_poll(bsn_device* d);
bsn_status bsn_device_set_att_mtu(bsn_device* d, uint16_t att_mtu);
bsn_status bsn_device_on_disconnect(bsn_device* d);
bsn_status bsn_device_send_status(bsn_device* d);
bsn_status bsn_device_get_state(const bsn_device* d, bsn_device_state* out);
/* BSN_ERR_INVALID if any ppm is above 1,000,000. NULL faults = all zero. */
bsn_status bsn_device_set_faults(bsn_device* d, const bsn_faults* faults);
bsn_status bsn_device_get_fault_stats(const bsn_device* d, bsn_fault_stats* out);

/* ---- client (iOS app) ---- */
typedef struct bsn_client bsn_client;
typedef enum bsn_log_result {
  BSN_LOG_COMPLETE = 0,
  BSN_LOG_TOO_LARGE = 1,
  BSN_LOG_FAILED = 2
} bsn_log_result;
/* Result carried by an ACK: what the device did with a delivered command. */
#define BSN_RESULT_OK 0u             /* applied (GET_LOG: transfer started) */
#define BSN_RESULT_REJECTED_STATE 1u /* not allowed in the current sensor state */
#define BSN_RESULT_REJECTED_VALUE 2u /* a value the device never accepts */
#define BSN_RESULT_BUSY 3u           /* GET_LOG while a transfer runs */
typedef struct bsn_client_callbacks {
  void* ctx;
  bsn_write_fn write;
  bsn_now_fn now;
  void (*on_telemetry)(void* ctx, uint8_t seq, uint16_t ppm, uint8_t state, uint32_t uptime_s);
  void (*on_status)(void* ctx, uint16_t fw_version, uint16_t threshold_ppm, bool fan_on);
  /* result (BSN_RESULT_*) is meaningful only when delivered is true */
  void (*on_command_outcome)(void* ctx, uint8_t seq, bool delivered, uint8_t result);
  void (*on_log)(void* ctx, bsn_log_result result, const uint8_t* data, size_t len);
} bsn_client_callbacks; /* event callbacks may be NULL; write and now are required */
bsn_client* bsn_client_create(const bsn_client_callbacks* cb, uint32_t timeout_ms, uint8_t max_retries);
void bsn_client_destroy(bsn_client* c);
bsn_status bsn_client_on_bytes(bsn_client* c, const uint8_t* data, size_t len);
bsn_status bsn_client_poll(bsn_client* c);
bsn_status bsn_client_reset(bsn_client* c); /* new connection */
bsn_status bsn_client_link_lost(bsn_client* c);
bsn_status bsn_client_set_threshold(bsn_client* c, uint16_t ppm, uint8_t* seq_out /* nullable */);
bsn_status bsn_client_set_fan(bsn_client* c, bool on, uint8_t* seq_out);
bsn_status bsn_client_silence_alarm(bsn_client* c, uint8_t* seq_out);
/* BUSY if a log transfer is in progress */
bsn_status bsn_client_request_log(bsn_client* c, uint8_t* seq_out);

/* ---- connection machine (iOS central) ---- */
typedef struct bsn_conn bsn_conn;
typedef enum bsn_conn_event {
  BSN_CONN_USER_CONNECT = 0,
  BSN_CONN_USER_DISCONNECT,
  BSN_CONN_DEVICE_FOUND,
  BSN_CONN_CONNECTED,
  BSN_CONN_CONNECT_FAILED,
  BSN_CONN_DISCOVERY_DONE,
  BSN_CONN_DISCOVERY_FAILED,
  BSN_CONN_LINK_LOST,
  BSN_CONN_BLUETOOTH_OFF
} bsn_conn_event;
/* state values: 0 IDLE 1 SCANNING 2 CONNECTING 3 DISCOVERING 4 READY 5 RECONNECT_WAIT */
/* Action bits returned by handle_event/poll; the platform executes them in this order. */
#define BSN_ACT_STOP_SCAN 1u
#define BSN_ACT_CANCEL_CONNECTION 2u
#define BSN_ACT_START_SCAN 4u
#define BSN_ACT_CONNECT 8u
#define BSN_ACT_DISCOVER 16u
#define BSN_ACT_RESET_SESSION 32u /* new link: call bsn_client_reset */
#define BSN_ACT_LINK_DOWN 64u     /* link lost: call bsn_client_link_lost */
typedef struct bsn_conn_info {
  uint8_t state;
  uint32_t attempt, retry_in_ms, rejected_events;
} bsn_conn_info;
bsn_conn* bsn_conn_create(void); /* default timings: 10 s timeouts, backoff 1 s..30 s */
void bsn_conn_destroy(bsn_conn* c);
/* actions_out may be NULL. BSN_ERR_INVALID if `e` is not a bsn_conn_event value. */
bsn_status bsn_conn_handle_event(bsn_conn* c, bsn_conn_event e, uint32_t now_ms, uint8_t* actions_out);
bsn_status bsn_conn_poll(bsn_conn* c, uint32_t now_ms, uint8_t* actions_out);
bsn_status bsn_conn_get_info(const bsn_conn* c, uint32_t now_ms, bsn_conn_info* out);
const char* bsn_conn_state_name(uint8_t state); /* "IDLE"... ; "?" if unknown */

/* ---- log records and names ---- */
typedef struct bsn_log_record {
  uint32_t uptime_s;
  uint8_t from_state, to_state;
  uint16_t ppm;
} bsn_log_record;
size_t bsn_log_record_count(size_t len); /* len / 8 */
/* BSN_ERR_INVALID if `i` is out of range or a state code is invalid. */
bsn_status bsn_log_record_at(const uint8_t* data, size_t len, size_t i, bsn_log_record* out);
const char* bsn_sensor_state_name(uint8_t state); /* "IDLE".."COOLDOWN"; "?" if unknown */
const char* bsn_ack_result_name(uint8_t result);  /* "OK", "REJECTED_STATE", "REJECTED_VALUE", "BUSY"; "?" */

#ifdef __cplusplus
}
#endif

#endif /* BSN_C_API_H */
