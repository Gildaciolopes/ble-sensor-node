# Tasks: ESP32 Firmware

**Gates**: `make build && make test && make lint`, `make test-linux`, `make firmware` (both ESP32
envs + native tests).

- [ ] T001 `core/library.json`; `firmware/platformio.ini` with `esp32dev` (UART hex), `esp32dev-ble`
  (NimBLE), `native` (tests); `firmware/lib/bsn_fw/` helpers + `firmware/test/test_helpers/`
  (Unity: hex line reader valid/invalid/odd/comments/separators/too long/split frames, hex line
  formatting with the decoded comment, adc_to_ppm bounds and rounding, output mirroring per state).
- [ ] T002 `firmware/src/main.cpp`, `src/uart_link.*`, `src/ble_link.*` (NimBLE, `#if
  BSN_TRANSPORT_BLE`); outputs and reading wiring; `make firmware` runs `pio run -e esp32dev -e
  esp32dev-ble` and `pio test -e native`; CI firmware job the same; lint covers `firmware/`.
- [ ] T003 `firmware/wokwi/scenario.yaml`, `wokwi.toml` check, CI `wokwi` job (push to main,
  secret-gated); `firmware/README.md`.
- [ ] T004 Docs: `docs/protocol.md` (UART hex line mode, BLE local name `BSN-ESP32`),
  `docs/architecture.md` (firmware layout), README roadmap item; review gate; PR.
