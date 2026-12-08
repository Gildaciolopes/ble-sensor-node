# Feasibility study: building it without hardware

Constraint: no ESP32 board, no budget for parts. Available: a MacBook Air (Apple silicon, Bluetooth),
an iPhone 15 on iOS 26, Xcode iOS simulators, and Docker Compose for Linux. Research done on
2026-12-08.

| Question | Answer | Source |
|---|---|---|
| Can a Mac act as a BLE peripheral (GATT server)? | Yes, `CBPeripheralManager` since macOS 10.9 | [Apple: Core Bluetooth overview](https://developer.apple.com/library/archive/documentation/NetworkingInternetWeb/Conceptual/CoreBluetooth_concepts/CoreBluetoothOverview/CoreBluetoothOverview.html), [CBPeripheralManager](https://developer.apple.com/documentation/corebluetooth/cbperipheralmanager) |
| Can an iPhone connect to it as a central? | Yes, `CBCentralManager`. Known forum reports of occasional drops on some Macs: the app's reconnect state machine must handle them | [Apple Developer Forums](https://origin-devforums.apple.com/forums/thread/843320) |
| Does the iOS Simulator support Bluetooth? | No: the app must run on a physical iPhone | Apple documentation |
| Can I install on my own iPhone for free? | Yes, with a free Apple ID (Personal Team): profiles expire after 7 days, re-run from Xcode | [Apple: membership comparison](https://developer.apple.com/support/compare-memberships) |
| Can Swift call C++? | Yes: a C API always works; Swift 5.9+ also has direct C++ interop (`interoperabilityMode(.Cxx)`) with some limits | [swift.org: C++ interop](https://www.swift.org/documentation/cxx-interop/project-build-setup), [status](https://swift.org/documentation/cxx-interop/status) |
| Can Wokwi simulate the ESP32 with BLE? | **No.** Bluetooth is "not implemented" for every ESP32 variant. Wi-Fi and UART are supported | [Wokwi ESP32 guide](https://docs.wokwi.com/guides/esp32) |
| Does Wokwi have a gas sensor? | Yes, `wokwi-gas-sensor` (MQ2, analog + digital out) | [Wokwi gas sensor](https://docs.wokwi.com/parts/wokwi-gas-sensor) |
| Can Wokwi run in CI? | Yes, `wokwi/wokwi-ci-action`, free tier 50 simulation minutes / 30 days, 5 min per run | [Wokwi CI](https://docs.wokwi.com/wokwi-ci/github-actions) |
| Can the ESP32 firmware be built in CI without a board? | Yes, PlatformIO `pio run` on GitHub Actions; NimBLE-Arduino via `lib_deps` | [PlatformIO + GitHub Actions](https://docs.platformio.org/en/stable/integration/ci/github-actions.html), [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) |
| Where do Linux checks run? | Docker Compose (`make test-linux`, Ubuntu 24.04 + GCC), next to the macOS/Clang build. Containers on macOS run inside a VM with **no access to the Mac's Bluetooth radio**, so Linux covers build, unit tests and the CLI decoder, not live BLE | Docker / Colima architecture |
| Live BLE from Linux later? | Possible on a native Linux host with `bluetoothctl` → `menu gatt` or BlueZ D-Bus. A C++ client through SimpleBLE is possible but the library is BUSL-1.1 since 2025, so BlueZ D-Bus directly is preferred | [bluetoothctl-gatt(1)](https://man.archlinux.org/man/bluetoothctl-gatt.1.en), [SimpleBLE](https://github.com/OpenBluetoothToolbox/SimpleBLE) |
| What are the iOS simulators good for? | UI, unit tests and the connection state machine against a fake central. Real BLE only on the iPhone 15 | Apple documentation |

## Conclusion

Feasible with zero hardware cost:

- **Real BLE** end to end: macOS simulator (device) ↔ iPhone app (central).
- **Packet loss** proven with deterministic fault-injection tests, which is more convincing than
  hand-testing a radio.
- **ESP32 firmware** compiled in CI and run in Wokwi over UART (same protocol, different
  transport); the BLE adapter compiles but can only be exercised on a real board later.

Risk to watch: Mac-as-peripheral connection stability varies by machine. Mitigation: the
reconnect state machine and the transfer resume rules are first-class requirements.
