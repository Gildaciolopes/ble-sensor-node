# Contract: C API (`core/include/bsn/c_api.h`) and line format

```c
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum bsn_status {
  BSN_OK = 0, BSN_ERR_NULL = 1, BSN_ERR_BUSY = 2, BSN_ERR_INVALID = 3, BSN_ERR_NO_MEMORY = 4
} bsn_status;

const char* bsn_version(void);                      /* e.g. "0.4.0" */
uint16_t bsn_crc16(const uint8_t* data, size_t len); /* NULL with len 0 → 0xFFFF */
/* Formats one complete frame. Returns the line length (without NUL) that a big enough buffer
   would hold, or 0 if `frame` is not a valid frame. Writes at most cap-1 chars + NUL. */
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
  uint8_t state; uint16_t ppm, threshold_ppm; bool buzzer_on, fan_on;
  uint32_t uptime_s, log_records, rejected_commands, rejected_get_log;
  bool log_transfer_active;
} bsn_device_state;
bsn_device* bsn_device_create(const bsn_device_config* cfg /* NULL = defaults */,
                              bsn_write_fn write, bsn_now_fn now, void* ctx);
void bsn_device_destroy(bsn_device* d);
bsn_status bsn_device_on_bytes(bsn_device* d, const uint8_t* data, size_t len);
bsn_status bsn_device_set_reading(bsn_device* d, uint16_t ppm);
bsn_status bsn_device_poll(bsn_device* d);
bsn_status bsn_device_set_att_mtu(bsn_device* d, uint16_t att_mtu);
bsn_status bsn_device_on_disconnect(bsn_device* d);
bsn_status bsn_device_send_status(bsn_device* d);
bsn_status bsn_device_get_state(const bsn_device* d, bsn_device_state* out);

/* ---- client (iOS app) ---- */
typedef struct bsn_client bsn_client;
typedef enum bsn_log_result { BSN_LOG_COMPLETE = 0, BSN_LOG_TOO_LARGE = 1, BSN_LOG_FAILED = 2 } bsn_log_result;
typedef struct bsn_client_callbacks {
  void* ctx;
  bsn_write_fn write;
  bsn_now_fn now;
  void (*on_telemetry)(void* ctx, uint8_t seq, uint16_t ppm, uint8_t state, uint32_t uptime_s);
  void (*on_status)(void* ctx, uint16_t fw_version, uint16_t threshold_ppm, bool fan_on);
  void (*on_command_outcome)(void* ctx, uint8_t seq, bool delivered);
  void (*on_log)(void* ctx, bsn_log_result result, const uint8_t* data, size_t len);
} bsn_client_callbacks;   /* event callbacks may be NULL; write and now are required */
bsn_client* bsn_client_create(const bsn_client_callbacks* cb, uint32_t timeout_ms, uint8_t max_retries);
void bsn_client_destroy(bsn_client* c);
bsn_status bsn_client_on_bytes(bsn_client* c, const uint8_t* data, size_t len);
bsn_status bsn_client_poll(bsn_client* c);
bsn_status bsn_client_reset(bsn_client* c);            /* new connection */
bsn_status bsn_client_link_lost(bsn_client* c);
bsn_status bsn_client_set_threshold(bsn_client* c, uint16_t ppm, uint8_t* seq_out /* nullable */);
bsn_status bsn_client_set_fan(bsn_client* c, bool on, uint8_t* seq_out);
bsn_status bsn_client_silence_alarm(bsn_client* c, uint8_t* seq_out);
bsn_status bsn_client_request_log(bsn_client* c, uint8_t* seq_out);  /* BUSY if a log transfer is in progress */
```

The client owns a 512-byte log buffer (`EventLog::kMaxBytes`). `on_log` fires once per request.

## Line format (`bsn/format.hpp`, shared by CLI and C API)

| Type | Line |
|---|---|
| TELEMETRY | `TELEMETRY seq=40 ppm=180 state=MONITORING uptime=3605s crc=OK` |
| STATUS | `STATUS seq=1 fw=1.0 threshold=350ppm fan=ON crc=OK` (fw = major.minor from high/low byte) |
| CMD_SET_THRESHOLD | `CMD SET_THRESHOLD seq=12 value=350ppm crc=OK` |
| CMD_FAN | `CMD FAN seq=13 on=1 crc=OK` |
| CMD_SILENCE_ALARM | `CMD SILENCE_ALARM seq=14 crc=OK` |
| CMD_GET_LOG | `CMD GET_LOG seq=255 crc=OK` |
| LOG_CHUNK | `LOG_CHUNK seq=7 total=10 offset=4 len=4 data=DEADBEEF crc=OK` |
| ACK | `ACK seq=41 acked=12 crc=OK` |
| NACK | `NACK seq=41 nacked=12 reason=BAD_CRC crc=OK` |
| unknown type | `UNKNOWN type=0x55 seq=3 len=2 crc=OK` |
| invalid payload | `<NAME> seq=N payload=INVALID(BAD_LENGTH\|INVALID_VALUE) crc=OK` |
| rejected candidate (CLI only) | `INVALID reason=BAD_CRC` / `BAD_VERSION` / `BAD_LENGTH` |

State names: `IDLE MONITORING ALARM VENTING COOLDOWN`. NACK reasons: `BAD_CRC UNKNOWN_TYPE
BAD_LENGTH INVALID_VALUE BUSY`. `<NAME>` for invalid payload: `TELEMETRY`, `STATUS`,
`CMD SET_THRESHOLD`, … (same prefix as the valid line).

## Parser rejection hook

`FrameSink` gains `virtual void on_reject(RejectReason) {}` (default no-op) with
`enum class RejectReason : uint8_t { BadVersion, BadLength, BadCrc }`, called once per rejected
candidate in the same places the stats are incremented.
