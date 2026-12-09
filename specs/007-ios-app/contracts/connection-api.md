# Contract: connection machine, log records, BSNKit central layer

## C++ (`core/include/bsn/connection.hpp`)

```cpp
namespace bsn {
enum class ConnState : std::uint8_t { Idle, Scanning, Connecting, Discovering, Ready, ReconnectWait };
enum class ConnEvent : std::uint8_t {
  UserConnect, UserDisconnect, DeviceFound, Connected, ConnectFailed,
  DiscoveryDone, DiscoveryFailed, LinkLost, BluetoothOff
};
// Bitmask of things the platform must do, in this order: StopScan, CancelConnection, StartScan,
// Connect, Discover. ResetSession = new link (call client reset); LinkDown = link lost (call
// client link_lost).
enum ConnAction : std::uint8_t {
  kActNone = 0, kActStopScan = 1, kActCancelConnection = 2, kActStartScan = 4, kActConnect = 8,
  kActDiscover = 16, kActResetSession = 32, kActLinkDown = 64
};
struct ConnConfig {
  std::uint32_t scan_timeout_ms = 10000, connect_timeout_ms = 10000, discovery_timeout_ms = 10000;
  std::uint32_t backoff_initial_ms = 1000, backoff_max_ms = 30000;
};
class ConnectionMachine {
 public:
  explicit ConnectionMachine(const ConnConfig& cfg = {}) noexcept;
  std::uint8_t on_event(ConnEvent e, std::uint32_t now_ms) noexcept; // returns ConnAction bits
  std::uint8_t poll(std::uint32_t now_ms) noexcept;                 // timeouts / backoff
  ConnState state() const noexcept;
  std::uint32_t attempt() const noexcept;        // failed attempts since last READY (0 when READY/IDLE)
  std::uint32_t retry_in_ms(std::uint32_t now_ms) const noexcept; // RECONNECT_WAIT only, else 0
  std::uint32_t rejected_events() const noexcept;
};
}
```

### Transition table (everything else is rejected: counted, no state change, `kActNone`)

| From | Event / time | To | Actions |
|---|---|---|---|
| IDLE | UserConnect | SCANNING | StartScan |
| SCANNING | DeviceFound | CONNECTING | StopScan \| Connect |
| SCANNING | scan timeout, first attempt (attempt == 0) | IDLE | StopScan |
| SCANNING | scan timeout, reconnecting (attempt > 0) | RECONNECT_WAIT | StopScan |
| CONNECTING | Connected | DISCOVERING | Discover |
| CONNECTING | ConnectFailed, LinkLost or connect timeout | RECONNECT_WAIT | CancelConnection |
| DISCOVERING | DiscoveryDone | READY | ResetSession |
| DISCOVERING | DiscoveryFailed, LinkLost or discovery timeout | RECONNECT_WAIT | CancelConnection |
| READY | LinkLost | RECONNECT_WAIT | LinkDown |
| RECONNECT_WAIT | backoff elapsed | SCANNING | StartScan |
| any ≠ IDLE | UserDisconnect | IDLE | StopScan if SCANNING; CancelConnection if CONNECTING/DISCOVERING/READY; LinkDown if READY |
| any ≠ IDLE | BluetoothOff | IDLE | LinkDown if READY (CoreBluetooth already dropped everything) |

Entering RECONNECT_WAIT increments `attempt` and sets the wait to
`min(backoff_initial << (attempt − 1), backoff_max)` → 1, 2, 4, 8, 16, 30, 30… s. Reaching READY or
IDLE resets `attempt` to 0. Timeouts use `time_reached` (wrap-safe). `poll` performs at most one
transition.

## Log records (`core/include/bsn/event_log.hpp`)

```cpp
/// Decodes record `i` of a serialized log (8 bytes each). False if out of range or a state code
/// is invalid.
bool parse_log_record(const std::uint8_t* data, std::size_t len, std::size_t i, LogRecord& out) noexcept;
```

## C API additions (`c_api.h`)

```c
typedef struct bsn_conn bsn_conn;
typedef enum bsn_conn_event { BSN_CONN_USER_CONNECT = 0, BSN_CONN_USER_DISCONNECT, BSN_CONN_DEVICE_FOUND,
  BSN_CONN_CONNECTED, BSN_CONN_CONNECT_FAILED, BSN_CONN_DISCOVERY_DONE, BSN_CONN_DISCOVERY_FAILED,
  BSN_CONN_LINK_LOST, BSN_CONN_BLUETOOTH_OFF } bsn_conn_event;
/* state values: 0 IDLE 1 SCANNING 2 CONNECTING 3 DISCOVERING 4 READY 5 RECONNECT_WAIT */
#define BSN_ACT_STOP_SCAN 1u
#define BSN_ACT_CANCEL_CONNECTION 2u
#define BSN_ACT_START_SCAN 4u
#define BSN_ACT_CONNECT 8u
#define BSN_ACT_DISCOVER 16u
#define BSN_ACT_RESET_SESSION 32u
#define BSN_ACT_LINK_DOWN 64u
typedef struct bsn_conn_info { uint8_t state; uint32_t attempt, retry_in_ms, rejected_events; } bsn_conn_info;
bsn_conn* bsn_conn_create(void);               /* default timings (10 s, backoff 1 s..30 s) */
void bsn_conn_destroy(bsn_conn* c);
bsn_status bsn_conn_handle_event(bsn_conn* c, bsn_conn_event e, uint32_t now_ms, uint8_t* actions_out);
bsn_status bsn_conn_poll(bsn_conn* c, uint32_t now_ms, uint8_t* actions_out);
bsn_status bsn_conn_get_info(const bsn_conn* c, uint32_t now_ms, bsn_conn_info* out);
const char* bsn_conn_state_name(uint8_t state); /* "IDLE"… ; "?" if unknown */

typedef struct bsn_log_record { uint32_t uptime_s; uint8_t from_state, to_state; uint16_t ppm; } bsn_log_record;
size_t bsn_log_record_count(size_t len);         /* len / 8 */
bsn_status bsn_log_record_at(const uint8_t* data, size_t len, size_t i, bsn_log_record* out); /* INVALID if out of range/bad state */
const char* bsn_sensor_state_name(uint8_t state); /* "IDLE"…"COOLDOWN"; "?" */
```

`actions_out` may be NULL. `bsn_version` → `"0.6.0"`.

## Swift (`BSNKit`, no CoreBluetooth import)

```swift
public enum CentralPower { case unknown, poweredOff, unauthorized, unsupported, poweredOn }

public enum CentralEvent {
    case powerChanged(CentralPower)
    case discovered(peripheralID: UUID, name: String?)
    case connected, connectFailed, disconnected            // the one peripheral in use
    case servicesReady(maximumWriteLength: Int)            // service + 4 characteristics found, notify on
    case discoveryFailed
    case valueUpdated(characteristic: String, value: [UInt8])  // GATT UUID string (GATT.telemetry…)
}

@MainActor public protocol CentralManaging: AnyObject {
    var onEvent: ((CentralEvent) -> Void)? { get set }
    var power: CentralPower { get }
    func startScan(service: String)
    func stopScan()
    func connect(peripheralID: UUID)
    func cancelConnection()
    func discover()                                       // services, characteristics, enable notify
    func write(_ bytes: [UInt8], to characteristic: String)  // with response
    func read(_ characteristic: String)
}

@MainActor public final class CentralController: ObservableObject {
    public init(central: CentralManaging, timeoutMs: UInt32 = 500, maxRetries: UInt8 = 5)
    @Published public private(set) var power: CentralPower
    @Published public private(set) var state: String        // "IDLE"…"RECONNECT_WAIT"
    @Published public private(set) var attempt: Int
    @Published public private(set) var retryInMs: Int
    @Published public private(set) var telemetry: Telemetry?   // ppm, state name, uptime, seq
    @Published public private(set) var status: DeviceStatus?   // fw "1.0", threshold, fan
    @Published public private(set) var commandInFlight: String?  // "SET_THRESHOLD 400"…
    @Published public private(set) var lastOutcome: CommandOutcome?  // name, seq, delivered
    @Published public private(set) var logRecords: [LogEntry]   // uptime, from, to, ppm (names)
    @Published public private(set) var logState: LogDownloadState  // idle, downloading, done(count), failed(reason)
    public func connect(nowMs: UInt32)
    public func disconnect(nowMs: UInt32)
    public func setThreshold(_ ppm: UInt16)
    public func setFan(_ on: Bool)
    public func silenceAlarm()
    public func downloadLog()
    public func tick(nowMs: UInt32)                        // poll machine + client
}
```

Behaviour: `CentralController` feeds `CentralEvent`s to the machine (`discovered` →
`DEVICE_FOUND` and remembers the ID; `connected`; `connectFailed`; `servicesReady` →
`DISCOVERY_DONE`; `discoveryFailed`; `disconnected` → `LINK_LOST`; `powerChanged(not on)` →
`BLUETOOTH_OFF`), executes returned actions on the central in the bit order above
(`ResetSession` → `bsn_client_reset` + read `status`; `LinkDown` → `bsn_client_link_lost`),
routes `valueUpdated` from `telemetry`/`response`/`status` into `bsn_client_on_bytes`, sends client
writes to `command`, and reads `status` after a delivered command. Commands and log requests are
ignored unless READY.
