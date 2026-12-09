# sim-macos

macOS app that plays the role of the sensor device over **real BLE**, so the whole system runs
without an ESP32.

- `CBPeripheralManager` publishes the GATT service from [docs/protocol.md](../docs/protocol.md)
  (local name `BSN-Sim`).
- Protocol and state machines come from `core/` through the C API (`BSNKit` wraps it).
- Simulated gas sensor: a ppm slider with Normal / Leak presets.
- Seeded fault injection (drop, corrupt, duplicate, 0-100% each) with live counters and a frame log.

Requires a Mac with Bluetooth and the Bluetooth permission granted on first launch.

## Build and run

Requires Xcode 15+ and [XcodeGen](https://github.com/yonaskolb/XcodeGen) (`brew install xcodegen`).
The `.xcodeproj` is generated and not committed; no Apple team ID is stored in the repo.

```bash
cd sim-macos
xcodegen generate
open BSNSimulator.xcodeproj
```

In Xcode: target **BSNSimulator**, Signing & Capabilities, set Signing Certificate to
**Sign to Run Locally** (no team needed), then Run. The first launch asks for the Bluetooth
permission; allow it. The window shows `Advertising: BSN-Sim` once Bluetooth is on.

Command-line build (unsigned, what CI runs): `make sim-macos` from the repo root. The app lands in
`build/sim-macos/Build/Products/Debug/BSNSimulator.app`.

## Manual BLE test (owner, real hardware)

Agents and CI cannot use Bluetooth, so this script is how the real radio path is verified. It
needs the Mac running the app and an iPhone with **nRF Connect** (or **LightBlue**). Values are
hex; paste any received value into `bsn-decode` to read it:

```bash
echo "A5 01 01 00 07 00 78 00 01 0F 00 00 00 1D 87" | ./build/tools/cli/bsn-decode
# TELEMETRY seq=0 ppm=120 state=MONITORING uptime=15s crc=OK
```

| # | Do | Expect |
|---|---|---|
| 1 | Run the app, allow Bluetooth | Window shows Bluetooth on, `Advertising: BSN-Sim` |
| 2 | iPhone: nRF Connect → Scanner | `BSN-Sim` listed, service `24AC5FA0-0C71-4872-A05F-17D09B4B597A` |
| 3 | Connect | 4 characteristics: telemetry (notify), command (write), response (notify), status (read) |
| 4 | Enable notify on **telemetry** | One 15-byte value per second starting `A5 01 01`; the app shows the central and the ATT MTU (515 between iOS 26 and macOS 26; older iPhones often 185) |
| 5 | Move the ppm slider | Bytes 7–8 (ppm, little-endian) follow the slider |
| 6 | Enable notify on **response**; read **status** | Status is 13 bytes starting `A5 01 02`; every read returns fresh values (threshold, fan) |
| 7 | Write `A50110000200900189B6` to **command** (`CMD_SET_THRESHOLD 400`, seq 0) | Response notifies `A5017E0002000000F861` (ACK seq 0, result `00` OK); the app shows threshold 400 |
| 8 | Write the same bytes again | Another ACK with the same result; threshold unchanged (duplicate ACKed, not re-applied) |
| 9 | Write `A50111010100003FA4` (`CMD_FAN on=0`, seq 1) | `A5017E0102000102DAD8`: ACK seq 1 with result `02` (rejected: value, fan off is never accepted); the app's *rejected commands* counter +1 |
| 10 | After warm-up (10 s), press **Leak** (650 ppm) | Telemetry state byte (9th) becomes `02` (ALARM), then `03` (VENTING) after ~2 s |
| 11 | Press **Normal** (120 ppm) | State `04` (COOLDOWN), then `01` (MONITORING) after 30 s |
| 12 | Write `A501130200004655` (`CMD_GET_LOG`, seq 2) | ACK seq 2, then a `LOG_CHUNK` (`A5 01 20 00 …`) on response. You cannot ACK it by hand in time, so the first chunk repeats about every 0.5 s, 6 times in total (1 + 5 retries), then the transfer is abandoned: the app's *retransmissions* counter goes up by 5, whatever the number of chunks the log needs |
| 13 | Fault panel: enable **drop** at 50% | Telemetry arrives with gaps; the frame log shows `FAULT dropped outgoing packet`; the out-dropped counter grows |
| 14 | Enable **corrupt** at 100% (drop off), write the step 7 bytes with a new seq: `A501100502002C01BECE` (`CMD_SET_THRESHOLD 300`, seq 5) | No ACK (the corrupted incoming write fails the CRC); frame log shows `FAULT corrupted incoming packet`. Turn corrupt off and write it again: ACK, threshold 300 |
| 15 | Disconnect in nRF Connect | The app shows no central; advertising continues |

Report which rows passed, with the iOS and macOS versions, so the README can state the date of the
last manual verification.

Last manual verification: **2026-12-09**, MacBook (Apple silicon, macOS 26.4) ↔ iPhone 15
(iOS 26.7.3) with nRF Connect: all 15 rows passed. Observed ATT MTU 515; with 18 log records the
whole log (144 B) fit in one `LOG_CHUNK`.

In nRF Connect the characteristics show only their UUIDs: telemetry `F85F4E06-…`, command
`E2B3AA66-…`, response `AAF9A53A-…`, status `FFC04E30-…`. Write commands as a byte array (hex),
not as text.
