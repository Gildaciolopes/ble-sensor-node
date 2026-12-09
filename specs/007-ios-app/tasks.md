# Tasks: iOS Central App

**Gates**: `make build && make test && make lint`, `make test-linux`, `make firmware` (core
changes), `swift test`, `make ios-test` (BSNKit tests on an iPhone simulator), `make ios-app`
(unsigned simulator build), `make sim-macos` (still builds).

## Phase 1: Core (C++, blocks Phase 2)

- [x] T001 [US2][US5] `core/include/bsn/connection.hpp` + `core/src/connection.cpp` +
  `core/tests/connection_test.cpp` per [contracts/connection-api.md](contracts/connection-api.md):
  every row of the transition table, every rejected event per state (count, no change), backoff
  sequence 1/2/4/8/16/30/30 s, attempt reset on READY and IDLE, scan timeout to IDLE vs
  RECONNECT_WAIT, connect/discovery timeouts, wrap-safe times (start near `0xFFFFFF00`),
  `retry_in_ms`. `parse_log_record` in `event_log.hpp/.cpp` + tests (round trip with
  `serialize`, out of range, bad state code). C API: `bsn_conn_*`, `bsn_log_record_*`,
  `bsn_sensor_state_name`, `bsn_conn_state_name`, version `0.6.0`; tests in `c_api_test.cpp`
  (NULL for every new function, a scripted connect → ready → link lost → backoff → ready run) and
  `c_api_c_test.c` (one call of each from C). `docs/state-machines.md` (connection diagram with the
  added transitions, timeouts and backoff table) and `docs/protocol.md` (log record helper note)
  in the same change.

## Phase 2: Swift (parallel after T001)

- [x] T002 [P] [US1–US5] `swift/BSNKit/Central.swift` (`CentralPower`, `CentralEvent`,
  `CentralManaging`), `ConnectionMachine.swift`, `SensorClient.swift` (wraps `bsn_client`:
  callbacks via `Unmanaged`, `Telemetry`, `DeviceStatus`, `CommandOutcome`, `LogEntry`,
  `LogDownloadState`), `CentralController.swift` per contract.
  `swift/BSNKitTests/FakeCentral.swift` (records calls; scriptable events; optional wiring to a
  `DeviceSimulator` so writes reach a real `bsn_device` and its notifications come back as
  `valueUpdated`), `CentralControllerTests.swift`: happy path to READY, telemetry and status
  shown, discovery failure → RECONNECT_WAIT → retry after 1 s, unexpected disconnect then
  backoff 1 s/2 s, user disconnect from each state, Bluetooth off, command round trip with
  outcome delivered + status re-read, command failed when the fake drops writes, buttons ignored
  unless READY, multi-chunk log download at ATT_MTU 23 (≥ 3 chunks) shown as records, log failed
  on link loss. Existing `swift test` stays green.
- [x] T003 [P] [US1–US4] `ios-app/project.yml` (iOS 17, SwiftUI app `BSNMonitor`, depends on the
  local package product `BSNKit`, `Config/App.xcconfig` with `#include? "Local.xcconfig"`, no
  team), `Resources/Info.plist` (`NSBluetoothAlwaysUsageDescription`), `Sources/BSNMonitorApp.swift`,
  `Sources/CoreBluetoothCentral.swift` (thin `CentralManaging` over `CBCentralManager` /
  `CBPeripheral`, main queue, write with response, picks the 4 characteristics by UUID, enables
  notify on telemetry + response, reports `servicesReady` once both notify states are on),
  `Sources/ContentView.swift` (connection card with state/attempt/retry countdown and
  Connect/Disconnect, live reading, controls with threshold stepper + Send, Fan on, Silence,
  last outcome, log list + Download), 10 ms main timer calling `tick`. `.gitignore`
  `ios-app/Config/Local.xcconfig`. Makefile `ios-app` (xcodegen + `xcodebuild build -sdk
  iphonesimulator CODE_SIGNING_ALLOWED=NO`) and `ios-test` (`xcodebuild test -scheme BSN-Package
  -destination id=$(IOS_SIM)`). CI macOS job runs both. `ios-app/README.md` with build/run (own
  iPhone: copy `Local.xcconfig.example`, set team) and the manual Mac ↔ iPhone script.

## Phase 3: Polish

- [x] T004 `docs/architecture.md` (central layer, adapter, tests on simulator), README structure
  line (`ios-app/` no longer "planned"), README roadmap note (no tick until the owner's manual
  test); review gate; PR.

## Phase 4: Hardware in the loop (added after the merge)

- [x] T005 `ios-app/UITests/HardwareInTheLoopTests.swift` (connect + command + log; reconnect after
  the Mac app restarts), `scripts/hil-ios.sh` / `make hil-ios`, accessibility identifiers in the
  views; adapter fix: invalidated service → link lost (found by the first run). Run on the
  owner's iPhone 15 on 2026-12-09: passing.
