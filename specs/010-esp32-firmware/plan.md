# Implementation Plan: ESP32 Firmware

**Branch**: `010-esp32-firmware` | **Date**: 2026-12-09 | **Spec**: [spec.md](spec.md)

## Summary

The firmware becomes a thin shell around `DeviceNode`: Arduino clock, ADC reading, GPIO outputs
and one of two transport adapters (UART for Wokwi, NimBLE build-only). The core is a local
PlatformIO library. Pure helpers are host-tested with PlatformIO `native`.

## Constitution Check

| Principle | Status |
|---|---|
| I. Honest README | Pass: BLE build marked build-only, not tested on hardware; Wokwi claims only what the scenario checks |
| II. Portable core | Pass: core unchanged except a PlatformIO manifest; firmware excludes `c_api.cpp` (no heap) |
| III. Spec and code together | Pass: no frame/state change; `docs/protocol.md` notes the UART hex line mode and the BLE local name |
| IV. Deterministic tests | Pass: native tests for helpers; Wokwi scenario deterministic (fixed timings) |
| V. Thin adapters | Pass: adapters move bytes; outputs mirror the sensor machine |
| VI. No secrets | Pass: `WOKWI_CLI_TOKEN` only as a GitHub secret, never in the repo |

## Design decisions

- **D1** `core/library.json`: `"build": {"srcDir": "src", "includeDir": "include", "srcFilter":
  ["+<*>", "-<c_api.cpp>"], "flags": ["-std=gnu++17"]}`; tests/CMake files are outside `src`.
- **D2** Environments: `[env]` shared (`lib_deps = symlink://../core`, `-std=gnu++17`,
  `build_unflags = -std=gnu++11`), `esp32dev` (`-DBSN_TRANSPORT_UART=1 -DBSN_UART_HEX=1`),
  `esp32dev-ble` (`-DBSN_TRANSPORT_BLE=1`, `h2zero/NimBLE-Arduino@^2`), `native` (tests only,
  `test_build_src = no`, helpers compiled from `lib/bsn_fw/` so they are shared).
- **D3** Helpers in `firmware/lib/bsn_fw/` (header + cpp, no Arduino headers): `HexLineReader`
  (feed chars, yields byte buffers per completed line or an error), `format_hex_line`
  (bytes → `> HEX  # decoded`, using `bsn::format_frame`), `adc_to_ppm`, `Outputs mirror(sensor)`.
- **D4** UART hex mode: the adapter must emit one line per frame. `DeviceNode` writes whole frames
  per `Transport::write` call (verify; if not, buffer until a full frame via the core parser).
- **D5** NimBLE adapter mirrors `sim-macos` routing; notifications with `notify()`; STATUS kept as
  the status characteristic value (`setValue`), and a read callback triggers `send_status()` first
  so reads are fresh (as in sim-macos).
- **D7** Wokwi CI: `wokwi/wokwi-ci-action@v1` with `path: firmware`, `scenario: wokwi/scenario.yaml`,
  `timeout: 60000`; job `if: github.event_name == 'push' && github.ref == 'refs/heads/main'`, step
  skipped when the secret is empty.
