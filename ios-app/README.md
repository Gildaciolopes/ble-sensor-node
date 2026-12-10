# ios-app: BSN Monitor

SwiftUI iPhone app (iOS 17+) that acts as the BLE central for the BSN sensor node. It is a thin
`CoreBluetooth` adapter (`Sources/CoreBluetoothCentral.swift`) plus a SwiftUI screen. Every
decision (connection state machine with reconnect backoff, frame client with retransmission, log
download) lives in the portable C++ core, reached through `BSNKit` (`CentralController`).

Shows: connection state with attempt and retry countdown, live ppm and sensor state, controls
(threshold, fan on, silence alarm), device status and the event log download.

## Build

The Xcode project is generated from `project.yml` (needs [XcodeGen](https://github.com/yonaskolb/XcodeGen))
and is not committed.

```bash
make ios-app     # unsigned build for the iOS Simulator
make ios-test    # BSNKit tests on an iOS Simulator
```

### Simulator (UI only)

The iOS Simulator has no Bluetooth: the app builds and runs, shows "Bluetooth: Unsupported" or
off, and cannot connect. Use it to check the layout only.

### Your iPhone

1. `cp ios-app/Config/Local.xcconfig.example ios-app/Config/Local.xcconfig` and set
   `DEVELOPMENT_TEAM` to your team ID. A free personal team (Apple ID) is enough. The file is
   git-ignored; never commit it.
2. `cd ios-app && xcodegen generate && open BSNMonitor.xcodeproj`.
3. Select your iPhone as the run destination and press Run.
4. On the iPhone: enable Developer Mode (Settings → Privacy & Security → Developer Mode), and
   trust the developer in Settings → General → VPN & Device Management.

## Hardware-in-the-loop test

`UITests/HardwareInTheLoopTests.swift` drives the app on a physical iPhone over real BLE against
`sim-macos` on the Mac next to it. `scripts/hil-ios.sh` (or `make hil-ios`) runs it and quits and
relaunches the Mac app when the reconnect test asks for it. Needs: the iPhone paired with the
Mac, unlocked and in Developer Mode, Bluetooth on and allowed for BSN Monitor, and your team in
`Config/Local.xcconfig`. It is not part of CI (no Bluetooth there).

| Test | Checks |
|---|---|
| `testConnectSendCommandAndDownloadLog` | Connect → READY, live telemetry, threshold command "applied" and read back in the status, Fan on outside ALARM "rejected: not allowed in this state", log download completes |
| `testReconnectsAfterDeviceRestart` | Mac app quit → RECONNECT_WAIT with growing attempts; Mac app relaunched → READY with the backoff reset |

Last run: 2026-12-09, iPhone 15 (iOS 26.7.3) ↔ MacBook (macOS 26.4): both tests passed, twice in a
row. The first run found a real bug: when the device app quits, macOS keeps the BLE link up and
only removes the GATT service, so the iPhone never saw a disconnect. The adapter now treats an
invalidated service as a lost link.
Re-run with protocol draft 0.2 (command result in the ACK) on 2026-12-09, same devices: both
tests passed; the threshold command showed "applied" and Fan on in MONITORING showed "rejected:
not allowed in this state".

Each `BSN-HIL` step also keeps a screenshot in `build/hil-ios.xcresult`; `scripts/hil-gif.sh`
(`make hil-gif`) turns the screenshots of the last run into `docs/media/ios-hil.gif`, the
animation in the main README (from the 2026-12-10 run, same devices, both tests passing).

The table below covers what the UI tests do not: alarm-time commands, Bluetooth off and fault
injection.

## Manual test: Mac simulator ↔ iPhone

Start `sim-macos` (BSNSimulator) on the Mac, then:

| # | Do | Expect |
|---|----|--------|
| 1 | Tap Connect on the iPhone | State goes SCANNING → CONNECTING → DISCOVERING → READY within 10 s; live ppm updates |
| 2 | Move the ppm slider on the Mac | iPhone ppm follows |
| 3 | Set threshold 400, tap Send threshold | Last command "applied"; Device status threshold shows 400 |
| 4 | Press Leak on the Mac | iPhone state badge goes ALARM |
| 5 | Within 2 s of ALARM, tap Fan on | "applied"; state VENTING and fan on. If you miss the window the device vents on its own after 2 s, and the late Fan on shows "rejected: not allowed in this state" |
| 6 | Press Normal on the Mac, wait for MONITORING (~30 s of COOLDOWN), press Leak again and tap Silence alarm within 2 s | "applied"; the Mac shows the buzzer off while the state stays ALARM until auto-vent |
| 7 | Tap Download log | Log shows Done with N records and the list is filled |
| 8 | Quit the Mac app | Within a few seconds (iOS notices the lost link): RECONNECT_WAIT 1 s, then SCANNING for up to 10 s, then RECONNECT_WAIT 2 s, 4 s…; attempt grows |
| 9 | Relaunch the Mac app | iPhone returns to READY; attempt back to 0, backoff reset |
| 10 | Tap Disconnect | State IDLE |
| 11 | Turn Bluetooth off on the iPhone | State IDLE and Bluetooth shows Off |
| 12 | Turn Bluetooth on, Connect, then enable Drop 30% in the Mac fault panel and send commands | Commands still get their result ("applied" or "rejected: …"), some after 1–3 s: a lost write or ACK costs the iPhone a 0.5 s timeout and a resend. The Drop counters on the Mac (out / in) grow. The Mac's *Retransmissions* counter stays put: it counts only the device's own resends (log chunks), not the iPhone's |

Hardware results are only claimed once the owner has run this table on a physical iPhone.

Last manual run of the steps the UI tests do not cover (fan on and silence during an alarm,
Bluetooth off, commands under 30% drop): 2026-12-09, iPhone 15 (iOS 26.7.3) ↔ MacBook (macOS
26.4), all passed; no command failed under drop. That run predates protocol draft 0.2, when the
outcome only said "delivered"; the result codes are covered by the UI test above and the unit
tests.
