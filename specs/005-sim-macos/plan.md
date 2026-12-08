# Implementation Plan: macOS Device Simulator over Real BLE

**Branch**: `005-sim-macos` | **Date**: 2026-12-08 | **Spec**: [spec.md](spec.md)

## Summary

Make the Mac the BLE device: a root SwiftPM package builds the C++ core (`BSNCore`, C API only)
and a testable Swift layer (`BSNKit`); an XcodeGen macOS app wires `CBPeripheralManager` to it.
Fault injection moves into the core device handle so the UI toggles are thin.

## Constitution Check

| Principle | Status |
|---|---|
| I. Honest README | Pass: roadmap tick only after CI green and the owner's manual BLE test, stated as manual |
| II. Portable core | Pass: fault injector allocation-free, seeded, in `core/` |
| III. Spec and code together | Pass: protocol/architecture docs updated |
| IV. Deterministic tests | Pass: injector seeded; BSNKit unit tests without radio |
| V. Thin adapters | Pass: `PeripheralController` only moves bytes/events; routing and queue in BSNKit |
| VI. No secrets | Pass: no team ID, ad-hoc local signing, unsigned CI |

## Design decisions

- **D1** One `Package.swift` at the repo root, reused by `ios-app` in F6.
- **D2** `core/include/module.modulemap` exposes only `bsn/c_api.h` to Swift; C++ headers stay
  invisible to Swift's importer.
- **D3** Main-thread 10 ms `Timer` drives `bsn_device_poll`; CoreBluetooth delegate on main queue,
  so no locking.
- **D4** Generated `.xcodeproj` is not committed.
