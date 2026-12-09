# Architecture and design decisions

## Layers

1. **`core/` (C++17)**: the whole protocol and every state machine. No I/O, no threads, no
   dynamic allocation in the hot path, no platform headers. Time comes from an injected clock;
   bytes go out through an injected `Transport` interface. This is what makes the logic testable
   on a laptop and portable to a microcontroller.
2. **Adapters**: thin code that connects the core to a real transport.
   - `firmware/`: NimBLE (BLE) or `Serial` (UART) on the ESP32.
   - `sim-macos/`: `CBPeripheralManager` on macOS.
   - Host tests: an in-memory link with fault injection.
3. **Clients**: the iOS app (CoreBluetooth central) and the Linux CLI decoder.

### C API (`core/include/bsn/c_api.h`)

The Swift apps reach the core only through a C99 header (decision D2). It exposes a **device**
handle (the whole device: sensor machine, event log, log transfer, telemetry, reliable endpoint)
for the macOS simulator, a **client** handle (reliable endpoint + log reassembly) for the iOS
app, and helpers (`bsn_version`, `bsn_crc16`, `bsn_format_frame`). Bytes and time go through
callbacks with a user context; events come back through callbacks. Handles are allocated once
in `create` with non-throwing `new`; nothing allocates afterwards, every call is `NULL`-safe and
returns a status code, and no exception can cross the boundary. A **connection machine** handle (`bsn_conn`) holds the central's connection state, timeouts and
backoff, and log records are decoded with `bsn_log_record_at`. A plain C test compiles the header
as C99.

### Swift package and the macOS simulator

A root `Package.swift` builds the same C++ sources as the CMake build into `BSNCore`, whose module
map exposes only `c_api.h` to Swift. `BSNKit` is plain Swift with no CoreBluetooth: GATT UUIDs,
frame → characteristic routing, a bounded notification queue, and `DeviceSimulator` (a wrapper
over the device handle with a frame log). It is unit-tested with `swift test` in CI.
`sim-macos/` is an XcodeGen app whose `PeripheralController` only moves bytes and events between
`CBPeripheralManager` and `DeviceSimulator`. Frames for a characteristic with no subscriber are
not queued, and the queue is cleared when a new session starts, so a central never receives stale
telemetry. Fault injection (drop / corrupt / duplicate, seeded)
runs inside the core device handle, so the UI toggles are just settings.

### iOS app (central)

`BSNKit` also holds the central side, still without CoreBluetooth: `CentralManaging` describes the
few calls the app needs (scan, connect, discover, write, read) with string UUIDs and byte arrays,
and reports everything through one `CentralEvent` enum. `CentralController` feeds those events to
the core connection machine (`bsn_conn`), runs the actions it returns, and routes notified bytes
into the core client (`bsn_client`), which handles ACKs, retries and log reassembly. Each command
outcome carries the device's result from the ACK (applied, rejected by state or value, busy), so
the app shows what the device did, not only that the command arrived.
`ios-app/` is an XcodeGen SwiftUI app whose `CoreBluetoothCentral` only translates between
`CBCentralManager` / `CBPeripheral` and that protocol. The tests replace it with `FakeCentral`,
which can be wired to a real `bsn_device`, so the connect, reconnect, command and multi-chunk log
paths run end to end without a radio, both with `swift test` on macOS and with `xcodebuild test`
on an iPhone simulator in CI. On real hardware, UI tests on a physical iPhone run against
`sim-macos` (`scripts/hil-ios.sh`). When a device app stops, macOS keeps the BLE link and only
removes the GATT service, so the adapter treats an invalidated service as a lost link.

### ESP32 firmware

`core/library.json` makes the core a local PlatformIO library (`c_api.cpp` excluded, so the
firmware never allocates; core warnings are errors there too). `firmware/src/main.cpp` builds a
`DeviceNode` with an Arduino clock, samples the gas sensor ADC every 100 ms (`adc_to_ppm`: a
simulated linear calibration, 0–4095 → 0–1000 ppm), and mirrors the sensor machine's buzzer and
fan outputs to GPIOs. The transport is chosen at build time: `esp32dev` uses the UART adapter
(hex lines, for Wokwi) and `esp32dev-ble` the NimBLE adapter (same GATT and routing as
`sim-macos`; NimBLE callbacks only queue bytes, `loop()` feeds the core under a mutex). Pure
helpers in `firmware/lib/bsn_fw/` (hex line codec, routing, ppm mapping, output mirroring) are
tested on the host with `pio test -e native`. A Wokwi scenario (`firmware/wokwi/scenario.yaml`)
runs the UART build in CI on pushes to `main`.

## Decisions

| # | Decision | Why |
|---|---|---|
| D1 | Protocol logic in C++17, not Swift | Same code on the ESP32, macOS and Linux; matches embedded/native targets |
| D2 | Swift talks to the core through a small **C API** (`extern "C"`) | Stable ABI, works the same in Xcode and SwiftPM, the same façade can later serve Android (JNI). Swift's direct C++ interop is an optional follow-up |
| D3 | Own framing + CRC16 on top of BLE | Same protocol over UART (no link-layer integrity) and recovery across reconnects |
| D4 | Stop-and-wait in v0.1 | Simplest correct design; windowing only if measurements justify it |
| D5 | Fault injection with fixed seeds | Reproducible tests for packet loss, duplication, reordering and corruption |
| D6 | macOS as the BLE device during development | Real radio link with zero hardware cost; ESP32 path stays buildable in CI |
| D7 | Linux live capture through BlueZ D-Bus is optional | Offline decoding of hex dumps covers the requirement; avoids pulling a BUSL-licensed BLE library |
| D8 | Linux checks in Docker Compose | Reproducible GCC build next to macOS Clang; no Bluetooth in containers, so live BLE stays Mac ↔ iPhone |

## Gates

Every change must keep these green (also run in CI):

```bash
make build && make test && make lint
make test-linux # Ubuntu + GCC in Docker Compose
make firmware   # when firmware/ or core/ changes
```
