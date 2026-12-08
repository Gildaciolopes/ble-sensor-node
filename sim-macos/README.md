# sim-macos (planned)

macOS app that plays the role of the sensor device over **real BLE**, so the whole system runs
without an ESP32.

- `CBPeripheralManager` publishes the GATT service from [docs/protocol.md](../docs/protocol.md).
- Protocol and state machines come from `core/` through a small C API (`extern "C"`).
- Simulated gas sensor: a ppm curve the user drives with a slider (normal, leak, venting).
- Fault-injection toggles (drop %, corrupt %) to demo recovery live.

Requires a Mac with Bluetooth and the Bluetooth permission granted on first launch.
