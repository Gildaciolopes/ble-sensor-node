# AGENTS.md: BLE Sensor Node

Portfolio project, public on GitHub, built with spec-driven development. Read first:
`README.md`, `docs/protocol.md`, `docs/state-machines.md`, `docs/architecture.md`,
`docs/feasibility.md`, then the spec folder of the feature being worked on (`specs/NNN-*/`).

## Non-negotiable rules

1. **Honest README.** A roadmap item is ticked only when it has tests and CI is green. Never
   claim hardware results that were not produced (there is no ESP32 board: BLE on the ESP32 is
   build-only until real hardware exists).
2. **`core/` stays portable C++17**: no I/O, no threads, no platform headers, no exceptions
   across the C API, injected clock and transport. Warnings are errors.
3. **Spec and code move together.** A change to the frame layout, message types or a state
   machine updates `docs/` and the tests in the same commit.
4. **Tests first for the protocol**: encoder/decoder, parser resync, retransmit and fault
   injection use fixed seeds and must be deterministic.
5. Swift reaches the core only through the C API in `core/include/bsn/c_api.h` (when it exists).
6. No secrets, signing certificates, provisioning profiles or Apple team IDs in the repo.
7. Code, comments, docs and commit messages in English.

## Gates

```bash
make build && make test && make lint
make test-linux      # GCC on Ubuntu in Docker Compose
make firmware        # when core/ or firmware/ changes
```

## Hardware reality

- Real BLE: macOS simulator (`sim-macos/`, `CBPeripheralManager`) ↔ iPhone (`ios-app/`).
- The iOS Simulator has no Bluetooth: iOS BLE behaviour is verified on a physical iPhone by the
  owner; agents cannot run it. Keep BLE adapters thin and the logic in `core/`.
- Wokwi has no Bluetooth: the ESP32 firmware uses UART there.
- Linux checks run in Docker Compose (`make test-linux`). Containers have no Bluetooth: Linux
  covers build, unit tests and the CLI, never live BLE.
- Owner's devices: MacBook Air (Apple silicon) as the BLE peripheral, iPhone 15 on iOS 26 as the
  central. iOS simulators are for UI and fake-central tests only.
