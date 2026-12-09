import XCTest

@testable import BSNKit

/// Controller + fake central + a real simulated device, all on one fake clock (no sleeps).
@MainActor private final class Rig {
    let central: FakeCentral
    let controller: CentralController
    let device: DeviceSimulator
    private let clock = ClockBox()
    var nowMs: UInt32 { clock.value }

    init(wired: Bool = true) {
        let central = FakeCentral()
        let box = clock
        self.central = central
        device = DeviceSimulator(now: { box.value }, write: { central.deviceOutput($0) })
        controller = CentralController(central: central)
        if wired { central.device = device }
    }

    /// Advances fake time in 100 ms steps: device first, then the controller.
    func advance(_ ms: UInt32, step: UInt32 = 100) {
        var left = ms
        while left > 0 {
            let s = min(step, left)
            clock.value += s
            left -= s
            device.poll()
            central.flush()
            controller.tick(nowMs: nowMs)
        }
    }

    func connectToReady() {
        controller.connect(nowMs: nowMs)
        central.bringLinkUp()
    }
}

final class ClockBox: @unchecked Sendable { var value: UInt32 = 1000 }

@MainActor final class CentralControllerTests: XCTestCase {
    private func makeRig(wired: Bool = true) -> Rig { Rig(wired: wired) }

    func testHappyPathToReady() {
        let r = makeRig()
        XCTAssertEqual(r.controller.state, "IDLE")
        r.controller.connect(nowMs: r.nowMs)
        XCTAssertEqual(r.controller.state, "SCANNING")
        XCTAssertEqual(r.central.startScanCount, 1)

        r.central.emit(.discovered(peripheralID: r.central.peripheralID, name: "BSN-Sim"))
        XCTAssertEqual(r.controller.state, "CONNECTING")
        XCTAssertEqual(r.central.stopScanCount, 1)
        XCTAssertEqual(r.central.connectIDs, [r.central.peripheralID])

        r.central.emit(.connected)
        XCTAssertEqual(r.controller.state, "DISCOVERING")
        XCTAssertEqual(r.central.discoverCount, 1)

        r.central.emit(.servicesReady(maximumWriteLength: 20))
        XCTAssertEqual(r.controller.state, "READY")
        XCTAssertEqual(r.controller.attempt, 0)
        XCTAssertEqual(r.central.reads, [GATT.status])
    }

    func testTelemetryAndStatusShown() {
        let r = makeRig()
        r.device.setReading(120)
        r.connectToReady()
        XCTAssertEqual(r.controller.status, DeviceStatus(firmware: "0.1", thresholdPpm: 300, fanOn: false))
        XCTAssertNil(r.controller.telemetry)
        r.advance(1500)
        let t = try? XCTUnwrap(r.controller.telemetry)
        XCTAssertEqual(t?.ppm, 120)
        XCTAssertNotEqual(t?.state, "?")
        XCTAssertFalse(t?.state.isEmpty ?? true)
    }

    func testIgnoresDiscoveryWhenNotScanning() {
        let r = makeRig(wired: false)
        r.central.emit(.discovered(peripheralID: r.central.peripheralID, name: nil))
        XCTAssertEqual(r.controller.state, "IDLE")
        XCTAssertTrue(r.central.connectIDs.isEmpty)
        // Later a real scan must not use the rejected ID.
        r.controller.connect(nowMs: r.nowMs)
        let other = UUID()
        r.central.emit(.discovered(peripheralID: other, name: nil))
        XCTAssertEqual(r.central.connectIDs, [other])
    }

    func testDiscoveryFailureWaitsThenScansAgain() {
        let r = makeRig(wired: false)
        r.controller.connect(nowMs: r.nowMs)
        r.central.emit(.discovered(peripheralID: r.central.peripheralID, name: nil))
        r.central.emit(.connected)
        r.central.emit(.discoveryFailed)
        XCTAssertEqual(r.controller.state, "RECONNECT_WAIT")
        XCTAssertEqual(r.central.cancelCount, 1)
        XCTAssertEqual(r.controller.attempt, 1)
        XCTAssertEqual(r.controller.retryInMs, 1000)
        r.advance(900)
        XCTAssertEqual(r.controller.state, "RECONNECT_WAIT")
        XCTAssertEqual(r.central.startScanCount, 1)
        XCTAssertEqual(r.controller.retryInMs, 100)
        r.advance(100)
        XCTAssertEqual(r.controller.state, "SCANNING")
        XCTAssertEqual(r.central.startScanCount, 2)
    }

    func testUnexpectedDisconnectBacksOffOneThenTwoSeconds() {
        let r = makeRig()
        r.connectToReady()
        XCTAssertEqual(r.controller.state, "READY")
        r.central.dropLink()
        XCTAssertEqual(r.controller.state, "RECONNECT_WAIT")
        XCTAssertEqual(r.controller.attempt, 1)
        XCTAssertEqual(r.controller.retryInMs, 1000)
        r.advance(1000)
        XCTAssertEqual(r.controller.state, "SCANNING")
        XCTAssertEqual(r.central.startScanCount, 2)

        r.central.emit(.discovered(peripheralID: r.central.peripheralID, name: nil))
        r.central.emit(.connectFailed)
        XCTAssertEqual(r.controller.state, "RECONNECT_WAIT")
        XCTAssertEqual(r.controller.attempt, 2)
        XCTAssertEqual(r.controller.retryInMs, 2000)
        r.advance(1900)
        XCTAssertEqual(r.controller.state, "RECONNECT_WAIT")
        r.advance(100)
        XCTAssertEqual(r.controller.state, "SCANNING")
        XCTAssertEqual(r.central.startScanCount, 3)
    }

    func testReconnectsToReadyAndResetsAttempt() {
        let r = makeRig()
        r.connectToReady()
        r.central.dropLink()
        r.advance(1000)
        r.central.bringLinkUp()
        XCTAssertEqual(r.controller.state, "READY")
        XCTAssertEqual(r.controller.attempt, 0)
        XCTAssertEqual(r.central.reads, [GATT.status, GATT.status])
    }

    func testUserDisconnectFromEveryState() {
        // SCANNING
        var r = makeRig(wired: false)
        r.controller.connect(nowMs: r.nowMs)
        r.controller.disconnect(nowMs: r.nowMs)
        XCTAssertEqual(r.controller.state, "IDLE")
        XCTAssertEqual(r.central.stopScanCount, 1)
        XCTAssertEqual(r.central.cancelCount, 0)

        // CONNECTING
        r = makeRig(wired: false)
        r.controller.connect(nowMs: r.nowMs)
        r.central.emit(.discovered(peripheralID: r.central.peripheralID, name: nil))
        r.controller.disconnect(nowMs: r.nowMs)
        XCTAssertEqual(r.controller.state, "IDLE")
        XCTAssertEqual(r.central.cancelCount, 1)

        // DISCOVERING
        r = makeRig(wired: false)
        r.controller.connect(nowMs: r.nowMs)
        r.central.emit(.discovered(peripheralID: r.central.peripheralID, name: nil))
        r.central.emit(.connected)
        r.controller.disconnect(nowMs: r.nowMs)
        XCTAssertEqual(r.controller.state, "IDLE")
        XCTAssertEqual(r.central.cancelCount, 1)

        // READY
        r = makeRig()
        r.connectToReady()
        r.controller.disconnect(nowMs: r.nowMs)
        XCTAssertEqual(r.controller.state, "IDLE")
        XCTAssertEqual(r.central.cancelCount, 1)

        // RECONNECT_WAIT
        r = makeRig()
        r.connectToReady()
        r.central.dropLink()
        let cancels = r.central.cancelCount
        r.controller.disconnect(nowMs: r.nowMs)
        XCTAssertEqual(r.controller.state, "IDLE")
        XCTAssertEqual(r.central.cancelCount, cancels)
        r.advance(5000)
        XCTAssertEqual(r.controller.state, "IDLE")
    }

    func testBluetoothOffGoesIdleWithoutCancel() {
        let r = makeRig()
        r.connectToReady()
        r.central.power = .poweredOff
        r.central.emit(.powerChanged(.poweredOff))
        XCTAssertEqual(r.controller.power, .poweredOff)
        XCTAssertEqual(r.controller.state, "IDLE")
        XCTAssertEqual(r.central.cancelCount, 0)
        // Commands are ignored while not READY.
        r.controller.setFan(true)
        XCTAssertNil(r.controller.commandInFlight)
    }

    func testCommandRoundTripDeliveredAndStatusReread() {
        let r = makeRig()
        r.connectToReady()
        let readsBefore = r.central.reads.count
        r.controller.setThreshold(400)
        XCTAssertEqual(r.controller.lastOutcome?.name, "SET_THRESHOLD 400")
        XCTAssertEqual(r.controller.lastOutcome?.delivered, true)
        XCTAssertEqual(r.controller.lastOutcome?.result, .applied)
        XCTAssertEqual(r.controller.lastOutcome?.text, "applied")
        XCTAssertNil(r.controller.commandInFlight)
        XCTAssertEqual(r.central.reads.count, readsBefore + 1)
        XCTAssertEqual(r.controller.status?.thresholdPpm, 400)
        XCTAssertEqual(r.device.state.threshold, 400)

        // CMD_FAN is accepted only in ALARM: delivered, but the ACK says it was refused.
        let reads = r.central.reads.count
        r.controller.setFan(true)
        XCTAssertEqual(r.controller.lastOutcome?.name, "SET_FAN ON")
        XCTAssertEqual(r.controller.lastOutcome?.delivered, true)
        XCTAssertEqual(r.controller.lastOutcome?.result, .rejectedState)
        XCTAssertEqual(r.controller.lastOutcome?.text, "rejected: not allowed in this state")
        XCTAssertEqual(r.central.reads.count, reads + 1)
        XCTAssertEqual(r.controller.status?.fanOn, false)
    }

    func testRejectedValueAndAppliedInAlarm() {
        let r = makeRig()
        r.connectToReady()
        r.controller.setThreshold(40)  // at or below the 50 ppm hysteresis
        XCTAssertEqual(r.controller.lastOutcome?.result, .rejectedValue)
        XCTAssertEqual(r.controller.lastOutcome?.text, "rejected: invalid value")
        XCTAssertEqual(r.device.state.threshold, 300)

        r.controller.setFan(false)  // never accepted: the state machine drives the fan
        XCTAssertEqual(r.controller.lastOutcome?.result, .rejectedValue)

        r.advance(11_000)  // warm-up done
        r.device.setReading(900)  // ALARM
        r.advance(100)
        r.controller.setFan(true)
        XCTAssertEqual(r.controller.lastOutcome?.result, .applied)
        XCTAssertEqual(r.controller.status?.fanOn, true)
    }

    func testCommandResultCodes() {
        XCTAssertEqual(CommandResult(code: 0), .applied)
        XCTAssertEqual(CommandResult(code: 1), .rejectedState)
        XCTAssertEqual(CommandResult(code: 2), .rejectedValue)
        XCTAssertEqual(CommandResult(code: 3), .busy)
        XCTAssertNil(CommandResult(code: 4))
        XCTAssertEqual(CommandResult.busy.text, "rejected: busy")
    }

    func testCommandInFlightUntilAckArrives() {
        let r = makeRig()
        r.connectToReady()
        r.central.holdDeviceOutput = true
        r.controller.silenceAlarm()
        XCTAssertEqual(r.controller.commandInFlight, "SILENCE_ALARM")
        // A second command is ignored while one waits.
        r.controller.setFan(true)
        XCTAssertEqual(r.controller.commandInFlight, "SILENCE_ALARM")
        r.central.holdDeviceOutput = false
        r.central.deliverHeld()
        XCTAssertNil(r.controller.commandInFlight)
        XCTAssertEqual(r.controller.lastOutcome?.name, "SILENCE_ALARM")
    }

    func testCommandFailsWhenWritesAreDropped() {
        let r = makeRig()
        r.connectToReady()
        r.central.dropWrites = true
        r.controller.setThreshold(500)
        XCTAssertEqual(r.controller.commandInFlight, "SET_THRESHOLD 500")
        r.advance(2900)
        XCTAssertEqual(r.controller.commandInFlight, "SET_THRESHOLD 500")
        r.advance(1100)
        XCTAssertNil(r.controller.commandInFlight)
        XCTAssertEqual(r.controller.lastOutcome?.delivered, false)
        XCTAssertNil(r.controller.lastOutcome?.result)
        XCTAssertEqual(r.controller.lastOutcome?.text, "failed")
        XCTAssertEqual(r.controller.lastOutcome?.name, "SET_THRESHOLD 500")
        // First send plus 5 retries, all identical.
        XCTAssertEqual(r.central.commandWrites.count, 6)
        XCTAssertEqual(r.controller.status?.thresholdPpm, 300)
    }

    func testCommandsAndLogIgnoredUnlessReady() {
        let r = makeRig()
        r.controller.setThreshold(400)
        r.controller.setFan(true)
        r.controller.silenceAlarm()
        r.controller.downloadLog()
        XCTAssertTrue(r.central.writes.isEmpty)
        XCTAssertNil(r.controller.commandInFlight)
        XCTAssertNil(r.controller.lastOutcome)
        XCTAssertEqual(r.controller.logState, .idle)

        r.controller.connect(nowMs: r.nowMs)
        r.controller.setThreshold(400)
        r.controller.downloadLog()
        XCTAssertTrue(r.central.writes.isEmpty)
        XCTAssertEqual(r.controller.logState, .idle)
    }

    /// Alternates the reading around the threshold so the device logs state transitions.
    private func makeTransitions(_ r: Rig) {
        r.advance(11_000)
        for _ in 0..<3 {
            r.device.setReading(900)
            r.advance(3000)
            r.device.setReading(50)
            r.advance(3000)
        }
        XCTAssertGreaterThanOrEqual(r.device.state.logRecords, 3)
    }

    func testMultiChunkLogDownloadAtMinimumMTU() {
        let r = makeRig()
        r.central.attMTU = 23
        makeTransitions(r)
        let expected = Int(r.device.state.logRecords)
        r.connectToReady()
        r.central.responseFrames.removeAll()
        r.controller.downloadLog()
        r.advance(5000)
        XCTAssertEqual(r.controller.logState, .done(count: expected))
        XCTAssertEqual(r.controller.logRecords.count, expected)
        let chunks = r.central.responseFrames.filter { $0.count > 2 && $0[2] == 0x20 }
        XCTAssertGreaterThanOrEqual(chunks.count, 3)
        // Oldest first, valid state names.
        let times = r.controller.logRecords.map(\.uptimeS)
        XCTAssertEqual(times, times.sorted())
        for e in r.controller.logRecords {
            XCTAssertNotEqual(e.from, "?")
            XCTAssertNotEqual(e.to, "?")
        }
        // A second download works too and replaces the list.
        r.controller.downloadLog()
        r.advance(5000)
        XCTAssertEqual(r.controller.logState, .done(count: Int(r.device.state.logRecords)))
    }

    func testLogFailsWhenLinkIsLostMidTransfer() {
        let r = makeRig()
        r.central.attMTU = 23
        makeTransitions(r)
        r.connectToReady()
        r.central.holdDeviceOutput = true
        r.controller.downloadLog()
        XCTAssertEqual(r.controller.logState, .downloading)
        r.central.deliverHeld(2)  // some frames arrive, the transfer is not complete
        XCTAssertEqual(r.controller.logState, .downloading)
        r.central.dropLink()
        XCTAssertEqual(r.controller.state, "RECONNECT_WAIT")
        guard case .failed = r.controller.logState else {
            return XCTFail("expected failed, got \(r.controller.logState)")
        }
        XCTAssertTrue(r.controller.logRecords.isEmpty)
    }

    func testConnectIgnoredUnlessPoweredOn() {
        let r = makeRig()
        r.central.power = .poweredOff
        r.central.emit(.powerChanged(.poweredOff))
        r.controller.connect(nowMs: r.nowMs)
        XCTAssertEqual(r.controller.state, "IDLE")
        XCTAssertEqual(r.central.startScanCount, 0)
        r.central.power = .poweredOn
        r.central.emit(.powerChanged(.poweredOn))
        r.controller.connect(nowMs: r.nowMs)
        XCTAssertEqual(r.controller.state, "SCANNING")
    }

    func testLinkLossClearsLiveData() {
        let r = makeRig()
        r.connectToReady()
        r.advance(1500)
        XCTAssertNotNil(r.controller.telemetry)
        XCTAssertNotNil(r.controller.status)
        r.central.dropLink()
        XCTAssertEqual(r.controller.state, "RECONNECT_WAIT")
        XCTAssertNil(r.controller.telemetry)
        XCTAssertNil(r.controller.status)
    }

    func testLogDownloadFailsWhenChunksStopArriving() {
        let r = makeRig()
        r.connectToReady()
        r.central.holdDeviceOutput = true
        r.controller.downloadLog()
        XCTAssertEqual(r.controller.logState, .downloading)
        r.central.deliverHeld(1)  // only the ACK of GET_LOG; the chunks never arrive
        r.advance(3000)
        XCTAssertEqual(r.controller.logState, .downloading)
        r.advance(600)  // 500 ms timeout x (5 retries + 2) = 3.5 s without a chunk
        guard case .failed = r.controller.logState else {
            return XCTFail("expected failed, got \(r.controller.logState)")
        }
        XCTAssertEqual(r.controller.state, "READY")
    }
}
