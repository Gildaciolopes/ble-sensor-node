# Feature Specification: iOS Central App

**Feature Branch**: `007-ios-app`

**Created**: 2026-12-09

**Status**: Draft

**Input**: User description: "F6: ios-app (Swift, SwiftUI, CoreBluetooth central). Connection state
machine from docs/state-machines.md with backoff; live telemetry, commands (set threshold, fan,
silence alarm), event log download through the chunked transfer, using the core through the C API
client handle (bsn_client). Logic testable without Bluetooth: XCTest with a fake CBCentralManager
behind a protocol, running on the iPhone simulator via xcodebuild test. Unsigned CI build;
deployment target compatible with iOS 26 (iOS 17+). XcodeGen project, no team ID in the repo. At
the end, a manual Mac (sim-macos) ↔ iPhone 15 (iOS 26.7.3) test script."

## Clarifications

### Session 2026-12-09

- Q: Where does the connection state machine live? → A: In `core/` (constitution: every state
  machine is plain C++ with an injected clock, tested with fake time). A `ConnectionMachine`
  takes events (connect/disconnect taps, device found, connected, connect failed, discovery done,
  discovery failed, link lost, Bluetooth off) and time, and returns actions (start/stop scan,
  connect, cancel connection, discover). It is exposed through the C API; Swift only turns
  CoreBluetooth callbacks into events and actions into CoreBluetooth calls.
- Q: Which transitions does the diagram lack? → A: Cancelling from any non-IDLE state goes to IDLE
  (the user taps disconnect while scanning, connecting, discovering or waiting); Bluetooth turning
  off goes to IDLE from any state; CONNECTING and DISCOVERING time out after 10 s into
  RECONNECT_WAIT; SCANNING times out after 10 s into IDLE (first attempt) or RECONNECT_WAIT
  (when reconnecting, so a device that is briefly out of range keeps being retried). Backoff
  1, 2, 4, 8, 16, 30, 30… s, reset when READY is reached. `docs/state-machines.md` is updated in
  the same commit.
- Q: How does the app find the device? → A: Scan for the service UUID; the first peripheral
  advertising it (local name `BSN-Sim` or the firmware's name) is used. No device picker in v1.
- Q: What does a command button show? → A: The command outcome from the core: "delivered" (ACKed:
  delivered and valid) or "failed" (retries exhausted). Whether the device applied it is visible
  in telemetry/status, not in the outcome (ACK ≠ accepted; a result code stays a possible later
  improvement). One command at a time: buttons are disabled while a command is in flight.
- Q: How is the event log shown? → A: As a list of records (time, from state → to state, ppm),
  decoded by a core helper exposed in the C API (record layout lives in one place).
- Q: How are writes sent? → A: Write with response on `command`. Responses (`ACK`, `NACK`,
  `LOG_CHUNK`) arrive on `response`; telemetry on `telemetry`; `status` is read on READY and after
  each delivered command.
- Q: What can agents verify? → A: Core C++ tests (connection machine, log decoding), `swift test`
  (BSNKit with a fake central), `xcodebuild test` of the BSNKit tests on an iPhone simulator, and an
  unsigned app build in CI. Real BLE is verified by the owner with `sim-macos` and the iPhone; the
  README item is ticked only after that.

## User Scenarios & Testing *(mandatory)*

### User Story 1 - Connect and watch live readings (Priority: P1)

The owner opens the app on the iPhone, taps Connect, and within a few seconds sees the connection
state go SCANNING → CONNECTING → DISCOVERING → READY, then the live gas reading, the device state
and uptime refreshing every second.

**Independent Test**: the fake central drives the app logic through scan → connect → discovery →
subscribe; telemetry bytes fed to the fake show up in the view model. Manual: Mac simulator +
iPhone.

**Acceptance Scenarios**:

1. **Given** Bluetooth on and the device advertising, **When** the user taps Connect, **Then** the
   app reaches READY and shows telemetry within 10 s.
2. **Given** READY, **When** a telemetry frame arrives, **Then** the screen shows its ppm, state and
   uptime.
3. **Given** READY, **When** the status is read, **Then** threshold, fan and firmware version are
   shown.
4. **Given** Bluetooth off, **When** the app opens, **Then** it shows that Bluetooth is off and
   Connect is disabled.

---

### User Story 2 - Reconnect on its own (Priority: P1)

If the link drops (Mac app quit, out of range), the app waits and retries with growing delays,
showing the state and the next retry time, and returns to READY when the device is back.

**Acceptance Scenarios**:

1. **Given** READY, **When** the link drops unexpectedly, **Then** the app goes to RECONNECT_WAIT
   with a 1 s delay, then 2 s, 4 s… up to 30 s on repeated failures.
2. **Given** RECONNECT_WAIT, **When** the device advertises again, **Then** the app reaches READY
   and the backoff resets to 1 s.
3. **Given** any state other than IDLE, **When** the user taps Disconnect, **Then** the app goes to
   IDLE and stops scanning or connecting.

---

### User Story 3 - Send commands (Priority: P1)

The owner sets the alarm threshold, turns the fan on during an alarm, and silences the buzzer, and
sees whether each command was delivered.

**Acceptance Scenarios**:

1. **Given** READY, **When** the user sets the threshold to 400, **Then** the outcome shows
   "delivered" and the status shows 400.
2. **Given** a command in flight, **When** the user looks at the buttons, **Then** they are disabled
   until the outcome arrives.
3. **Given** the device is unreachable mid-command, **When** retries are exhausted, **Then** the
   outcome shows "failed".

---

### User Story 4 - Download the event log (Priority: P2)

The owner taps "Download log" and sees the device's state changes as a list, however many chunks
the transfer needed.

**Acceptance Scenarios**:

1. **Given** READY, **When** the user downloads the log, **Then** the list shows every record
   (time, from → to, ppm), oldest first.
2. **Given** a transfer in progress, **When** the link drops, **Then** the app shows the download
   failed and the list is unchanged.

---

### User Story 5 - Logic testable without Bluetooth (Priority: P1)

Every piece of app logic (connection machine, event wiring, command and log handling) runs in
tests without a radio: C++ tests in `core/`, Swift tests against a fake central on the Mac and on
an iPhone simulator.

### Edge Cases

- Bluetooth turns off while READY: app goes to IDLE and shows Bluetooth off.
- Bluetooth permission denied: app shows "Bluetooth permission denied" and how to enable it.
- Discovery finds the service but a characteristic is missing: discovery failed → RECONNECT_WAIT.
- Notify enable fails: discovery failed → RECONNECT_WAIT.
- A frame arrives split across notifications: the core parser reassembles it.
- Log request while a transfer runs: the button is disabled (core returns busy).
- App goes to background: v1 does not keep the link alive in the background (no background mode);
  on return the machine reconnects if needed.

## Requirements *(mandatory)*

### Functional Requirements

- **FR-001**: Core `ConnectionMachine` (C++17, no heap, injected time) with the states of
  `docs/state-machines.md` (IDLE, SCANNING, CONNECTING, DISCOVERING, READY, RECONNECT_WAIT), the
  added transitions in Clarifications, backoff, timeouts, and every undrawn transition rejected;
  deterministic C++ tests.
- **FR-002**: C API for the connection machine (create/destroy or embedded in the client, event
  functions, poll, state + next retry time + attempt count) and a log record decoder; NULL-safe;
  tests in C and C++.
- **FR-003**: `BSNKit` gains a central-side layer that compiles on iOS and macOS: a `CentralManaging`
  / `PeripheralHandling` protocol pair mirroring the CoreBluetooth calls used, a controller that
  maps CoreBluetooth events to machine events and machine actions to calls, and a client wrapper
  over `bsn_client` (telemetry, status, command outcomes, log records).
- **FR-004**: A fake central/peripheral implements the protocols for tests; tests cover the happy
  path, discovery failure, unexpected disconnect with backoff, user cancel, Bluetooth off,
  telemetry/status decoding, a command round trip and a multi-chunk log download (bytes produced
  by a real `bsn_device` wired to the fake).
- **FR-005**: `ios-app/` XcodeGen project (iOS 17+, SwiftUI), `Info.plist` with
  `NSBluetoothAlwaysUsageDescription`, no team ID, generated `.xcodeproj` not committed; screens:
  connection (state, retry countdown, Connect/Disconnect), live reading, controls (threshold,
  fan, silence) with outcomes, log list.
- **FR-006**: The CoreBluetooth adapter in the app is thin: it wraps `CBCentralManager` /
  `CBPeripheral` behind the protocols and holds no decisions.
- **FR-007**: `make ios-app` (xcodegen + unsigned build for the iOS simulator) and
  `make ios-test` (`xcodebuild test` on an iPhone simulator); CI runs both on macOS.
- **FR-008**: `ios-app/README.md` with build/run steps (including running on the owner's iPhone
  with a free personal team chosen locally, never committed) and the manual Mac ↔ iPhone test
  script; README roadmap item ticked only after green CI **and** the owner's manual test.

### Key Entities

- **Connection state**: one of six states, attempt count, next retry time.
- **Telemetry reading**: ppm, device state, uptime, sequence.
- **Device status**: firmware version, threshold, fan.
- **Command outcome**: command, sequence, delivered or failed.
- **Log record**: uptime, from state, to state, ppm.

## Success Criteria *(mandatory)*

- **SC-001**: From tapping Connect next to an advertising device, the app shows live readings within
  10 seconds.
- **SC-002**: After the device disappears and returns, the app is showing readings again within the
  current backoff delay plus 10 seconds, without user action.
- **SC-003**: Every command shows its outcome within 3 seconds (delivered) or after the retry budget
  (failed).
- **SC-004**: A full event log (64 records) downloads and displays at the iPhone's MTU.
- **SC-005**: All logic tests pass in CI without Bluetooth; the app builds unsigned in CI.
- **SC-006**: No Apple team ID, certificate or profile in the repository.

## Assumptions

- iPhone 15 on iOS 26.7.3 for manual tests; deployment target iOS 17.
- One device at a time; no device picker, no background mode, no persistence of readings.
- The owner signs locally with their free personal team in Xcode; that setting stays out of git.
- `sim-macos` (F5) is the device for manual tests; the ESP32 firmware (F7) will advertise the same
  service.
