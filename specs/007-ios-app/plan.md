# Implementation Plan: iOS Central App

**Branch**: `007-ios-app` | **Date**: 2026-12-09 | **Spec**: [spec.md](spec.md)

## Summary

Put the connection state machine and log record decoding in the C++ core (C API), add a
CoreBluetooth-free central layer to `BSNKit` (protocols, controller, `bsn_client` wrapper, fake
central for tests), and build a thin SwiftUI iOS app with XcodeGen whose adapter wraps
`CBCentralManager` / `CBPeripheral` behind the protocols.

## Technical Context

- C++17 core, warnings as errors, Clang + GCC; GoogleTest via CTest.
- Swift 5 mode, swift-tools 5.9, root `Package.swift` (iOS 17 / macOS 14 already declared).
- XcodeGen; Xcode 26 locally; GitHub `macos` runner in CI.
- Tests without radio: CTest, `swift test` (macOS), `xcodebuild test -scheme BSN-Package` on an
  iPhone simulator.

## Constitution Check

| Principle | Status |
|---|---|
| I. Honest README | Pass: tick only after CI green and the owner's manual Mac ↔ iPhone test, stated as manual |
| II. Portable core | Pass: `ConnectionMachine` has no heap, no I/O, time passed in |
| III. Spec and code together | Pass: `docs/state-machines.md` gains the added transitions and timeouts in the same commit; protocol doc gains the log record helper note |
| IV. Deterministic tests | Pass: machine tested with explicit times; fake central drives BSNKit |
| V. Thin adapters | Pass: app adapter only converts CoreBluetooth calls/callbacks |
| VI. No secrets | Pass: personal team only in a git-ignored `ios-app/Config/Local.xcconfig` |

## Design decisions

- **D1** `ConnectionMachine` in `core/` (contract in [contracts/connection-api.md](contracts/connection-api.md)):
  events and `poll(now)` return a bitmask of actions; the Swift controller executes them. Time is a
  parameter (no Clock object), which keeps the C API free of callbacks.
- **D2** BSNKit stays CoreBluetooth-free: `CentralManaging` uses `String` UUIDs and `[UInt8]`
  values and reports events through one enum (`CentralEvent`). The app's `CoreBluetoothCentral`
  implements it; tests use `FakeCentral`, which can be wired to a real `bsn_device` (via
  `DeviceSimulator`) so log downloads and commands run end to end in tests.
- **D3** `CentralController` (`@MainActor`, `ObservableObject`) owns the machine, the client and the
  central; a 10 ms main-thread timer (in the app) calls `tick(nowMs:)`, tests call it with fake
  time.
- **D4** `xcodebuild test` on the iPhone simulator runs the package's `BSNKitTests` (scheme
  `BSN-Package`), so the same tests run on macOS (`swift test`) and iOS. The app target has no
  logic of its own to test.
- **D5** Signing: `project.yml` uses `Config/App.xcconfig` with `#include? "Local.xcconfig"`;
  `Local.xcconfig` (git-ignored) holds the owner's `DEVELOPMENT_TEAM`. CI builds with
  `CODE_SIGNING_ALLOWED=NO` for the simulator SDK.
- **D6** Simulator choice in the Makefile: first available iPhone simulator by UDID
  (`xcrun simctl list devices available`), overridable with `IOS_SIM=`.
- **D7** Writes use `.withResponse`; `status` is read on READY and after each delivered command.

## Project structure

```text
core/include/bsn/connection.hpp, core/src/connection.cpp, core/tests/connection_test.cpp
core/include/bsn/event_log.hpp (+ parse_log_record), core/tests/event_log_test.cpp
core/include/bsn/c_api.h, core/src/c_api.cpp, core/tests/c_api_test.cpp, c_api_c_test.c
swift/BSNKit/Central.swift            protocols + CentralEvent
swift/BSNKit/ConnectionMachine.swift  wrapper over bsn_conn
swift/BSNKit/SensorClient.swift       wrapper over bsn_client (+ log records)
swift/BSNKit/CentralController.swift  glue, published UI state
swift/BSNKitTests/FakeCentral.swift, CentralControllerTests.swift, ConnectionMachineTests.swift
ios-app/project.yml, Config/App.xcconfig, Resources/Info.plist, Sources/*.swift, README.md
Makefile (ios-app, ios-test), .github/workflows/ci.yml (macOS job), .gitignore
docs/state-machines.md, docs/architecture.md, docs/protocol.md
```

## Units (alethe)

- **U1** core (T001), `risky` (state machine) → Sonnet builder; lands first because the Swift
  side calls its C API.
- **U2** BSNKit central layer (T002) and **U3** iOS app + Makefile + CI (T003), in parallel after
  U1 (two Sonnet builders, worktrees, disjoint paths; U3 codes against the Swift contract).
- **T004** docs and README by the lead.
- Review gate on the full diff, then PR.
