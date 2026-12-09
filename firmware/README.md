# ESP32 firmware

A thin shell around the protocol core (`../core`): an Arduino clock, the gas sensor on the ADC, the
buzzer and fan on GPIO, and one transport adapter. All protocol logic (framing, reliability, the
sensor state machine, the event log) lives in the core; the firmware only moves bytes and pins.

| Environment | Transport | Runs where | Status |
|---|---|---|---|
| `esp32dev` | UART (hex lines by default) | Wokwi simulator | builds in CI; Wokwi scenario runs on push to `main` when the `WOKWI_CLI_TOKEN` secret exists |
| `esp32dev-ble` | BLE (NimBLE-Arduino 2.x) | a real ESP32 | **build-only, not tested on hardware** |
| `native` | none | the host | unit tests for the pure helpers (`pio test -e native`) |

The BLE build (`esp32dev-ble`) has never run on a board: there is none. It exposes the same GATT
service and routing as the macOS simulator (`sim-macos`), but CI only proves that it compiles.

## Pins

| Pin | Use |
|---|---|
| GPIO34 | MQ2 gas sensor analog out (ADC) |
| GPIO25 | buzzer |
| GPIO26 | fan (an LED in the Wokwi diagram) |

The buzzer and fan follow the sensor state machine (`SensorMachine::buzzer_on()` / `fan_on()`) after
every poll; nothing else drives them. The ADC is sampled every 100 ms.

**ADC calibration is simulated.** The 12-bit reading (0 to 4095) is mapped linearly to 0 to 1000
ppm. A real MQ2 is nonlinear, drifts with temperature and humidity and needs its own calibration.

## Build and test

Needs PlatformIO (`pio`), or `uv` (the Makefile falls back to `uvx --from platformio pio`).

```bash
make firmware                       # from the repository root: both ESP32 builds + native tests
cd firmware
pio run -e esp32dev                 # UART build (Wokwi)
pio run -e esp32dev-ble             # NimBLE build (build-only)
pio test -e native                  # host tests for lib/bsn_fw
```

The core is used as a local PlatformIO library (`core/library.json`, `lib_deps = symlink://../core`).
`c_api.cpp` is excluded, so the firmware never uses the heap through the C API.

## Run in Wokwi

Wokwi has no Bluetooth, so the simulated board talks over UART.

1. Build: `pio run -e esp32dev` (creates `.pio/build/esp32dev/firmware.bin` and `.elf`, which
   `wokwi.toml` points to).
2. Open `firmware/` in VS Code with the Wokwi extension and run "Wokwi: Start Simulator" (or upload
   `diagram.json` and the built firmware at wokwi.com).
3. In the serial monitor you see one decoded line per frame, for example:
   `> A501010907007603010A0000003EE2  # TELEMETRY seq=9 ppm=886 state=MONITORING uptime=10s crc=OK`
   (the first lines say `IDLE` during the 10 s warm-up).
4. The Wokwi gas sensor starts at its default 400 ppm, whose analog output this firmware's
   simulated linear scale reads as about 886 "ppm" (a real MQ2 needs calibration). That is above
   the default threshold of 300, so right after the warm-up the state goes to `ALARM` (buzzer on)
   and then `VENTING` after 2 s (fan LED on). Click the gas sensor and lower its ppm to bring the
   reading down; the state goes to `COOLDOWN` and, after 30 s, back to `MONITORING`.
5. Type a command as a hex line in the serial monitor input and press Enter:

   ```text
   A50110000200900189B6                 # CMD SET_THRESHOLD seq=0 value=400ppm
   A5 01 12 01 00 00 A2 7A              # CMD SILENCE_ALARM seq=1 (accepted only in ALARM)
   A5 01 11 02 01 00 01 C2 2F           # CMD FAN seq=2 on=1 (accepted only in ALARM)
   ```

   The device answers with `> ...  # ACK seq=0 acked=0 result=OK crc=OK` and applies the command;
   a command the state machine refuses is answered with `result=REJECTED_STATE` (fan or silence
   outside `ALARM`) or `result=REJECTED_VALUE` (threshold ≤ 50 ppm, fan off). You can use
   `bsn-decode` or the frame encoder in the core tests to produce more lines.

The CI scenario (`wokwi/scenario.yaml`) cannot move the gas sensor (Wokwi offers no automation
control for it), so it drives the states with two threshold commands instead: 2000 ppm (stays in
`MONITORING`, buzzer pin low), then 100 ppm (`ALARM` with GPIO25 high, then `VENTING` with GPIO26
high). Both ACKs must say `result=OK`; a final `CMD_FAN on=1` in `VENTING` must be ACKed with
`result=REJECTED_STATE`.

## Hex mode and binary mode

`BSN_UART_HEX=1` (default for `esp32dev`): each outgoing frame is one text line
`> <HEX>  # <decoded line>`, and the device accepts hex lines as incoming bytes. The input rules are
the ones of `bsn-decode`: hex bytes separated by whitespace, `:` or `,`; optional `0x` prefixes; `#`
starts a comment; CR, LF or CRLF end a line; a leading `>` is ignored, so an output line can be
pasted back. A bad line (odd digit count, invalid character, longer than 1100 characters) is
ignored and answered with a `# bad hex` line; nothing reaches the parser. The frames, the CRC and
the parser are unchanged: only the byte transport is text.

A full-size `LOG_CHUNK` is about 1100 characters, roughly 95 ms at 115200 baud; `loop()` waits for
the UART during that time (the 2 KB receive buffer keeps incoming bytes).

`BSN_UART_HEX=0`: raw binary frames on the serial port, for a real board and a host tool. Build with
`-DBSN_UART_HEX=0` in a copy of the `esp32dev` environment.

## Wokwi in CI

`wokwi/scenario.yaml` is a `wokwi-cli` scenario: boot, a `MONITORING` telemetry line, the hex
command above answered by `ACK seq=0`, gas to the maximum, `state=ALARM` and the buzzer pin high.
The CI job `wokwi` runs it with `wokwi/wokwi-ci-action@v1` only on a push to `main` and only when the
repository has a `WOKWI_CLI_TOKEN` secret (the free tier has a monthly minute limit). Without the
secret the job does nothing. To run it locally, set `WOKWI_CLI_TOKEN` in your shell and run
`wokwi-cli --scenario wokwi/scenario.yaml .` from `firmware/`.
