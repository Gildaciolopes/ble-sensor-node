# Feature Specification: ESP32 Firmware

**Feature Branch**: `010-esp32-firmware`

**Created**: 2026-12-09

**Status**: Draft

**Input**: User description: "F7: ESP32 firmware. Use the core as a local PlatformIO lib. UART adapter
that runs on Wokwi. NimBLE adapter, build-only, marked in the README as 'build-only, não testado em
hardware'. Optional wokwi-ci-action (free tier 50 min/month; run only on push to main)."

## Clarifications

### Session 2026-12-09

- Q: How does the firmware use the core? → A: `core/` gets a PlatformIO `library.json` (sources
  `src`, headers `include`, `c_api.cpp` excluded so the firmware never allocates); the firmware
  depends on it with `symlink://../core`. Same sources as the CMake, SwiftPM and Docker builds.
- Q: Which transports? → A: Two PlatformIO environments from one `main.cpp`: `esp32dev` (UART, runs
  in Wokwi) and `esp32dev-ble` (NimBLE-Arduino, same GATT service and routing as `sim-macos`,
  build-only). CI builds both. The README states the BLE build is not tested on hardware.
- Q: Binary frames on the Wokwi serial monitor are unreadable. What does the UART adapter send? →
  A: Two modes, chosen at build time. `BSN_UART_HEX=1` (the Wokwi environment): each outgoing frame
  is one line `> <HEX>  # <decoded line>` and the device accepts hex lines (same input rules as
  `bsn-decode`: whitespace, `:`/`,` separators, `#` comments) as incoming bytes; the frames, CRC
  and parser are unchanged, only the byte transport is text. `BSN_UART_HEX=0`: raw binary frames
  on the serial port (for a real board and a host tool). Default for `esp32dev` is hex.
- Q: How is the reading obtained? → A: `analogRead` of the gas sensor (MQ2 module, Wokwi
  `wokwi-gas-sensor`), mapped linearly from 0–4095 to 0–1000 ppm, sampled every 100 ms. This is a
  simulated calibration, documented as such; a real MQ2 needs calibration.
- Q: Outputs? → A: Buzzer and fan GPIOs follow `SensorMachine::buzzer_on()` / `fan_on()` after
  every poll; nothing else decides them.
- Q: What is tested where? → A: Pure firmware helpers (hex line codec, ADC → ppm mapping, output
  mirroring) are host-tested with PlatformIO's `native` environment (`pio test -e native`), run by
  `make firmware` and CI. Wokwi CI runs a scenario (boot → telemetry, a hex command → ACK, gas up →
  ALARM and buzzer pin high) only on push to `main` and only when the `WOKWI_CLI_TOKEN` secret
  exists. NimBLE behaviour is not verified anywhere (no board).

## User Scenarios & Testing *(mandatory)*

### User Story 1 - Firmware runs the same protocol in Wokwi (Priority: P1)

A reviewer opens the Wokwi project, starts the simulation, and sees one decoded `TELEMETRY` line per
second; moving the gas slider above the threshold turns the buzzer on and the state to ALARM, then
VENTING with the fan LED on; typing a command frame in hex returns an `ACK` line.

**Acceptance Scenarios**:

1. **Given** the simulation starts, **When** 11 s pass, **Then** telemetry lines show `MONITORING`.
2. **Given** MONITORING, **When** the gas sensor goes to its maximum, **Then** the buzzer pin goes
   high and telemetry shows `ALARM`, then `VENTING` with the fan pin high.
3. **Given** the line `A50110000200900189B6` is typed, **When** it is parsed, **Then** an `ACK seq=0`
   line follows and the next `STATUS` shows threshold 400.

### User Story 2 - BLE firmware builds for a real ESP32 (Priority: P2)

The NimBLE build advertises the same service and characteristics as `sim-macos`, so the iOS app
would connect to a real board unchanged. It compiles in CI; it has never run on hardware.

### User Story 3 - Firmware helpers tested on the host (Priority: P1)

Hex line parsing/formatting, ppm mapping and output mirroring run in `pio test -e native`.

### Edge Cases

- A hex line with invalid characters: ignored with a `# bad hex` comment line; the parser is not fed.
- An odd number of hex digits: the line is rejected the same way.
- A frame split across lines: reassembled by the core parser (bytes are fed in order).
- Long input lines (> 1100 chars): rejected, buffer reset.
- BLE disconnect mid log transfer: `on_disconnect()` (core aborts the transfer).

## Requirements *(mandatory)*

- **FR-001**: `core/library.json` (PlatformIO manifest, `c_api.cpp` excluded); firmware `lib_deps =
  symlink://../core`; core compiles with the ESP32 toolchain with warnings as errors for core
  sources.
- **FR-002**: `firmware/src/main.cpp` wires `DeviceNode` with an Arduino clock, a transport adapter,
  the ADC reading and the outputs; one code path, transport chosen by build flag.
- **FR-003**: UART adapter (hex and binary modes as clarified) with host-tested hex codec.
- **FR-004**: NimBLE adapter: GATT UUIDs from `docs/protocol.md`, local name `BSN-ESP32`, routing by
  frame TYPE (telemetry → telemetry notify, ACK/NACK/LOG_CHUNK → response notify, STATUS → status
  value), command writes → `on_bytes`, MTU from the connection, disconnect → `on_disconnect` and
  restart advertising.
- **FR-005**: `firmware/test/` native tests; `make firmware` builds both ESP32 environments and runs
  the native tests; CI does the same.
- **FR-006**: `firmware/diagram.json` + `wokwi.toml` run the UART build; `firmware/wokwi/scenario.yaml`
  for wokwi-cli; CI job `wokwi` on push to `main` only, skipped without the secret.
- **FR-007**: `firmware/README.md` (build, Wokwi steps, hex mode, pins, calibration note); main
  README roadmap: ESP32 item ticked only for what CI proves, BLE marked "build-only, não testado em
  hardware".

## Success Criteria *(mandatory)*

- **SC-001**: Both firmware environments build in CI; native tests pass in CI.
- **SC-002**: In Wokwi, a reviewer reproduces the three acceptance scenarios of US1 in under 2
  minutes using the README.
- **SC-003**: No README claim about BLE on the ESP32 beyond "builds".

## Assumptions

- ESP32 DevKit (esp32dev), Arduino framework, PlatformIO espressif32 platform; NimBLE-Arduino 2.x.
- Wokwi free tier; the owner creates the `WOKWI_CLI_TOKEN` secret if they want the CI job.
