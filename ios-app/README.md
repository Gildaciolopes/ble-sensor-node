# ios-app (planned)

Swift + SwiftUI app using `CoreBluetooth` in the central role.

- Connection state machine from [docs/state-machines.md](../docs/state-machines.md):
  scan → connect → discover → ready, with reconnect backoff.
- Live telemetry (ppm, sensor state), commands (threshold, fan, silence alarm) and event-log
  download through the chunked transfer.
- Frame encoding/decoding shared with the device through the C++ core (C API).

Runs on a physical iPhone only: the iOS Simulator has no Bluetooth. A free Apple ID is enough to
install it on your own device (the profile expires after 7 days).
