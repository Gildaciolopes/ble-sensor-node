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
