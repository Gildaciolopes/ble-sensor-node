# Tasks: macOS Device Simulator over Real BLE

**Gates**: `make build && make test && make lint`, `make test-linux`, `make firmware`,
`swift test`, `make sim-macos` (xcodegen + unsigned xcodebuild).

## Phase 1: Core fault injection (C++)

- [ ] T001 [P] `core/include/bsn/fault_injector.hpp` + `core/src/fault_injector.cpp` + tests:
  `FaultConfig {drop_ppm, corrupt_ppm, duplicate_ppm}`, seeded SplitMix64 in core,
  `Action decide(len)` → {drop | deliver(corrupt bit index or none) | deliver twice}; deterministic;
  stats. C API: `bsn_faults {uint32 drop_ppm, corrupt_ppm, duplicate_ppm; uint64 seed}`,
  `bsn_device_set_faults`, `bsn_fault_stats {out_dropped, out_corrupted, out_duplicated,
  in_dropped, in_corrupted, in_duplicated}`, `bsn_device_get_fault_stats`; applied in the device
  handle to the write callback (outgoing) and `bsn_device_on_bytes` (incoming). Also extend
  `bsn_device_state` with `frames_sent`, `retransmissions` (from the endpoint sender stats) and
  `frames_received` (parser frames). Tests in `core/tests/fault_injector_test.cpp` and
  `c_api_test.cpp`.

## Phase 2: Swift package (testable)

- [ ] T002 [P] Root `Package.swift` (swift-tools 5.9+, platforms macOS 14 / iOS 17): `BSNCore`
  (path `core`, sources `src`, publicHeadersPath `include`, C++17, custom
  `core/include/module.modulemap` exposing only `bsn/c_api.h`), `BSNKit` (`swift/BSNKit`),
  `BSNKitTests` (`swift/BSNKitTests`). BSNKit: `GATT` UUIDs, `FrameRouter`,
  `NotificationQueue`, `DeviceSimulator` (wraps `bsn_device*`, injected clock closure, frame log
  entries with `bsn_format_frame`), `attMTU(fromMaximumUpdateValueLength:)`. Tests for each.
  `make swift-test` target. `.gitignore` `.build/`, `*.xcodeproj`.

## Phase 3: App

- [ ] T003 `sim-macos/project.yml`, `sim-macos/Sources/` (App, `PeripheralController` adapter for
  `CBPeripheralManager`, SwiftUI views: status, sensor, faults, counters, frame log),
  `Info.plist`, entitlements; `make sim-macos` (xcodegen generate + `xcodebuild … CODE_SIGNING_ALLOWED=NO`);
  CI job `macos` (swift test + app build); `sim-macos/README.md` with run steps and the manual
  nRF Connect / LightBlue script
- [ ] T004 Docs: `docs/architecture.md` (Swift package layout, routing, queue), `docs/protocol.md`
  (local name, characteristic routing), README status note (no tick until the owner's manual test)
