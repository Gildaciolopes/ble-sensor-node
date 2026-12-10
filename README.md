# BLE Sensor Node

[![CI](https://github.com/Gildaciolopes/ble-sensor-node/actions/workflows/ci.yml/badge.svg)](https://github.com/Gildaciolopes/ble-sensor-node/actions/workflows/ci.yml)
![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C)
![Swift](https://img.shields.io/badge/Swift-CoreBluetooth-F05138)
![status](https://img.shields.io/badge/status-feature--complete-brightgreen)
[![release](https://img.shields.io/github/v/release/Gildaciolopes/ble-sensor-node)](https://github.com/Gildaciolopes/ble-sensor-node/releases)
[![license](https://img.shields.io/badge/license-MIT-blue)](LICENSE)

A gas-leak sensor node that talks to an iPhone over **Bluetooth Low Energy**, built around a
portable **C++17 protocol core**: binary framing, CRC16, sequence numbers, ACK/NACK,
retransmission and MTU-aware chunked transfers, driven by explicit state machines.

The goal is **reliable data transfer over an unreliable radio link**: every transfer must survive
dropped, duplicated, reordered and corrupted packets, and that is proven by fault-injection tests,
not assumed.

![bsn-faultdemo: 4 KB over a link dropping 30% of packets each way](docs/media/fault-demo.gif)

*`make demo`: the device sends 4 KB to the app as 32 chunks over a link that drops 30% of packets
in each direction. Every lost chunk or ACK is retransmitted after a 100 ms timeout, duplicates are
re-ACKed but not applied twice, and the data arrives identical. The run is simulated and seeded,
so it prints the same trace every time; a golden test in CI checks it line by line
([tools/demo](tools/demo/README.md)).*

<img src="docs/media/ios-hil.gif" alt="BSN Monitor on an iPhone 15 over real BLE" width="260" align="right">

**On real hardware**: the iOS app on an iPhone 15 talking over Bluetooth to the macOS device
simulator, captured by the [hardware-in-the-loop UI test](ios-app/README.md#hardware-in-the-loop-test):
connect, live reading, a threshold command the device **applied**, a fan command it **rejected**
(not allowed outside ALARM, reported in the ACK), the event log, then the Mac app is quit and the
iPhone reconnects with backoff. Each frame is a screenshot the test took at that step
(`make hil-ios && scripts/hil-gif.sh`).

> **Status: feature-complete** (release [v0.2.0](https://github.com/Gildaciolopes/ble-sensor-node/releases/tag/v0.2.0)).
> Built in the open, spec first (`specs/`). Every item in the checklist below has tests and runs in
> CI. The one open item is BLE on the ESP32: it compiles, but it has not run on a board yet. The
> protocol is still marked draft (0.2).

<br clear="right">

## Why it runs without hardware

The device logic lives in a hardware-independent C++ core. The same core runs on three targets:

| Target | Transport | Hardware needed |
|---|---|---|
| **macOS device simulator** (Swift + `CBPeripheralManager`) | **Real BLE** (the Mac's radio acts as the device) | none: any Mac |
| **ESP32 firmware** (PlatformIO, Arduino + NimBLE) | **UART** in the [Wokwi](https://wokwi.com) simulator; BLE (NimBLE) build-only, não testado em hardware | none to build and simulate (Wokwi does not emulate Bluetooth, so the simulator uses the same protocol over serial) |
| **Host tests** (GoogleTest, macOS/Clang + Linux/GCC in Docker) | In-memory link with fault injection (drop / duplicate / reorder / corrupt) | none |

Clients:

- **iOS app** (Swift + `CoreBluetooth`, central role): scan, connect, subscribe, send commands,
  reconnect with backoff. Runs on a physical iPhone (the iOS Simulator has no Bluetooth).
- **Linux CLI** (C++): decodes binary frames into human-readable lines, e.g.
  `CMD SET_THRESHOLD seq=12 value=350ppm crc=OK`.

```mermaid
flowchart LR
    subgraph core["core/ (C++17, no hardware deps)"]
        P[protocol: framing, CRC16, ACK/NACK, retransmit, chunking]
        SM[state machines: sensor, link, transfer]
    end
    core --> SIM["sim-macos/ (Swift, CBPeripheralManager)"]
    core --> FW["firmware/ (ESP32, NimBLE / UART in Wokwi)"]
    core --> CLI["tools/cli/ (Linux decoder)"]
    SIM <-- BLE GATT --> IOS["ios-app/ (Swift, CoreBluetooth)"]
    FW <-- BLE GATT --> IOS
```

## Roadmap

- [x] Repository, CI (Ubuntu: CMake + GoogleTest; ESP32 firmware build with PlatformIO)
- [x] CRC-16/CCITT-FALSE with reference test vectors
- [x] Draft protocol and state machine specs ([docs/protocol.md](docs/protocol.md), [docs/state-machines.md](docs/state-machines.md))
- [x] Frame encoder/decoder with a streaming parser (resyncs after garbage and corrupted bytes)
- [x] Reliable transfer: sequence numbers, ACK/NACK, timeout + retransmit, duplicate detection
- [x] Fault-injection link + tests (drop / duplicate / reorder / corrupt, fixed seeds): 4 KB
      arrives intact over a link losing 30% of packets each way, after 42 retransmissions
      ([details](docs/protocol.md#fault-injection-link-tests))
- [x] MTU-aware chunked transfer (device event log → app; tested at ATT_MTU 23, 185 and 517 over a
      lossy link)
- [x] Sensor state machine (`IDLE → MONITORING → ALARM → VENTING → COOLDOWN`), with hysteresis
      and every undrawn transition rejected by tests
- [x] Linux CLI decoder (`bsn-decode`, golden-file tests on macOS and in Docker on Linux)
- [x] macOS device simulator over real BLE (C API bridge to the C++ core); CI covers the Swift
      tests and the unsigned build, the radio path was verified by hand on 2026-12-09 (MacBook,
      macOS 26.4 ↔ iPhone 15, iOS 26.7.3, nRF Connect: all 15 steps of the
      [manual script](sim-macos/README.md#manual-ble-test-owner-real-hardware))
- [x] iOS app: connection state machine, telemetry, commands; logic tested without a radio in
      CI (C++ machine tests, a fake central, iPhone simulator), and on real hardware on
      2026-12-09 by [hardware-in-the-loop UI tests](ios-app/README.md#hardware-in-the-loop-test)
      on an iPhone 15 (iOS 26.7.3) against the macOS simulator: connect, live telemetry, a
      threshold command, log download, and reconnect with backoff after the device app restarts
- [x] ESP32 firmware: gas sensor, buzzer, fan, protocol over UART, checked in the Wokwi simulator
      by a CI scenario (hex command → ACK, MONITORING → ALARM with the buzzer pin high → VENTING
      with the fan pin high); helpers host-tested with `pio test -e native`
- [x] Command result in the ACK (protocol draft 0.2): the app shows whether the device applied a
      command or refused it (wrong state, invalid value, busy), also after a lost ACK; covered by
      core, C API and Swift tests and by the Wokwi scenario (`result=REJECTED_STATE`)
- [ ] ESP32 over BLE (NimBLE): **build-only, não testado em hardware** (compiles in CI; no board)

## Build and test

Requirements: CMake ≥ 3.20, a C++17 compiler, [uv](https://docs.astral.sh/uv/) (pinned
clang-format); PlatformIO is fetched through uv when not installed.

```bash
make build      # configure + build the C++ core
make test       # run the GoogleTest suite
make test-linux # same suite on Ubuntu 24.04 + GCC in Docker Compose
make lint       # clang-format check
make demo       # watch the reliable transfer survive 30% packet loss (bsn-faultdemo)
make decode FILE=dump.hex  # decode a hex dump (or: docker compose run --rm -T decode < dump.hex)
make firmware   # build the ESP32 firmware (uses an installed `pio`, otherwise runs PlatformIO through uv)
```

## Repository layout

```
core/        portable C++17 protocol + state machines, GoogleTest suite
firmware/    ESP32 (PlatformIO); Wokwi diagram for simulation
sim-macos/   macOS app acting as the BLE device (CoreBluetooth peripheral, XcodeGen)
ios-app/     iOS central app in Swift (SwiftUI, XcodeGen)
tools/cli/   bsn-decode: hex dump → one line per frame (Linux and macOS)
tools/demo/  bsn-faultdemo: live trace of a transfer over the fault-injection link
docs/        protocol, state machines, architecture, feasibility notes
```

## Documentation

- [Protocol specification (draft)](docs/protocol.md)
- [State machines](docs/state-machines.md)
- [Architecture and design decisions](docs/architecture.md)
- [Feasibility study: building it without hardware](docs/feasibility.md)

## License

MIT © Gildácio Lopes
