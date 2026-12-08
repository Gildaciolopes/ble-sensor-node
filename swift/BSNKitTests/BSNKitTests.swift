import BSNCore
import XCTest

@testable import BSNKit

final class RouterTests: XCTestCase {
    private func frame(type: UInt8) -> [UInt8] { [0xA5, 0x01, type, 0x00, 0x00, 0x00, 0x00, 0x00] }

    func testRoutesByType() {
        XCTAssertEqual(FrameRouter.route(frame(type: 0x01)), .telemetry)
        XCTAssertEqual(FrameRouter.route(frame(type: 0x7E)), .response)
        XCTAssertEqual(FrameRouter.route(frame(type: 0x7F)), .response)
        XCTAssertEqual(FrameRouter.route(frame(type: 0x20)), .response)
        XCTAssertEqual(FrameRouter.route(frame(type: 0x02)), .status)
    }

    func testUnknownAndShortFramesAreNil() {
        XCTAssertNil(FrameRouter.route(frame(type: 0x10)))
        XCTAssertNil(FrameRouter.route(frame(type: 0x55)))
        XCTAssertNil(FrameRouter.route([]))
        XCTAssertNil(FrameRouter.route([0xA5, 0x01]))
    }

    func testMTUClamp() {
        XCTAssertEqual(attMTU(maximumUpdateValueLength: 20), 23)
        XCTAssertEqual(attMTU(maximumUpdateValueLength: 0), 23)
        XCTAssertEqual(attMTU(maximumUpdateValueLength: 100), 103)
        XCTAssertEqual(attMTU(maximumUpdateValueLength: 514), 517)
        XCTAssertEqual(attMTU(maximumUpdateValueLength: 5000), 517)
    }
}

final class QueueTests: XCTestCase {
    func testFifoAndBackpressure() {
        var q = NotifyQueue()
        q.enqueue(.telemetry, [1])
        q.enqueue(.response, [2])
        q.enqueue(.status, [3])
        var sent: [[UInt8]] = []
        q.drain { _, f in
            if f == [2] { return false }
            sent.append(f)
            return true
        }
        XCTAssertEqual(sent, [[1]])
        XCTAssertEqual(q.count, 2)
        q.drain { _, f in
            sent.append(f)
            return true
        }
        XCTAssertEqual(sent, [[1], [2], [3]])
        XCTAssertTrue(q.isEmpty)
    }

    func testOverflowDropsOldestTelemetry() {
        var q = NotifyQueue(capacity: 3)
        q.enqueue(.telemetry, [1])
        q.enqueue(.response, [2])
        q.enqueue(.telemetry, [3])
        q.enqueue(.telemetry, [4])
        XCTAssertEqual(q.droppedCount, 1)
        XCTAssertEqual(q.snapshot.map { $0.frame }, [[2], [3], [4]])
    }

    func testOverflowDropsIncomingTelemetryWhenNoneQueued() {
        var q = NotifyQueue(capacity: 2)
        q.enqueue(.response, [1])
        q.enqueue(.status, [2])
        q.enqueue(.telemetry, [3])
        XCTAssertEqual(q.droppedCount, 1)
        XCTAssertEqual(q.count, 2)
    }

    func testResponsesAreNeverDropped() {
        var q = NotifyQueue(capacity: 2)
        for i in 0..<5 { q.enqueue(.response, [UInt8(i)]) }
        q.enqueue(.status, [9])
        XCTAssertEqual(q.count, 6)
        XCTAssertEqual(q.droppedCount, 0)
    }
}

final class DeviceSimulatorTests: XCTestCase {
    private var clock: UInt32 = 0
    private var written: [[UInt8]] = []

    private func makeSim() -> DeviceSimulator {
        DeviceSimulator(now: { [unowned self] in clock }, write: { [unowned self] in written.append($0) })
    }

    private func withCRC(_ body: [UInt8]) -> [UInt8] {
        let crc = bsn_crc16(body, body.count)
        return [0xA5] + body + [UInt8(crc & 0xFF), UInt8(crc >> 8)]
    }

    func testTelemetryAfterOneSecond() {
        let sim = makeSim()
        sim.setReading(450)
        for _ in 0..<100 {
            clock += 10
            sim.poll()
        }
        let telemetry = written.filter { FrameRouter.route($0) == .telemetry }
        XCTAssertEqual(telemetry.count, 1)
        XCTAssertEqual(telemetry.first?.count, 15)
        XCTAssertEqual(sim.frameLog.last?.direction, .outgoing)
    }

    func testSetThresholdCommandIsAckedAndApplied() {
        let sim = makeSim()
        sim.receive(withCRC([0x01, 0x10, 0x00, 0x02, 0x00, 0x90, 0x01]))
        XCTAssertEqual(sim.state.threshold, 400)
        let acks = written.filter { FrameRouter.route($0) == .response }
        XCTAssertEqual(acks.count, 1)
        XCTAssertEqual(acks[0][2], 0x7E)
        XCTAssertTrue(sim.frameLog.contains { $0.line == "CMD SET_THRESHOLD seq=0 value=400ppm crc=OK" })
    }

    func testFrameLogIsBounded() {
        let sim = makeSim()
        let cmd = withCRC([0x01, 0x12, 0x00, 0x00, 0x00])
        for _ in 0..<250 { sim.receive(cmd) }
        XCTAssertEqual(sim.frameLog.count, DeviceSimulator.frameLogCapacity)
    }

    func testConnectDisconnectAndStatus() {
        let sim = makeSim()
        sim.connect()
        sim.disconnect()
        sim.sendStatus()
        XCTAssertTrue(written.contains { FrameRouter.route($0) == .status })
    }

    func testDroppedPacketsAppearAsFaultLinesInFrameLog() {
        let sim = makeSim()
        sim.setFaults(drop: 100, corrupt: 0, duplicate: 0, seed: 7)
        sim.sendStatus()
        let drops = sim.frameLog.filter { $0.line == "FAULT dropped outgoing packet" }
        XCTAssertEqual(drops.count, 1)
        XCTAssertEqual(drops.first?.direction, .outgoing)
        XCTAssertEqual(UInt32(drops.count), sim.faultStats.outDropped)
    }

    func testDropAllWritesNothingAndClearingRestores() {
        let sim = makeSim()
        sim.setFaults(drop: 100, corrupt: 0, duplicate: 0, seed: 7)
        sim.sendStatus()
        for _ in 0..<150 {
            clock += 10
            sim.poll()
        }
        XCTAssertTrue(written.isEmpty)
        XCTAssertGreaterThan(sim.faultStats.outDropped, 0)

        sim.clearFaults()
        XCTAssertEqual(sim.faultStats, FaultStats())
        sim.sendStatus()
        XCTAssertEqual(written.filter { FrameRouter.route($0) == .status }.count, 1)
    }

    func testDuplicateAndIncomingDropCounted() {
        let sim = makeSim()
        sim.setFaults(drop: 0, corrupt: 0, duplicate: 100, seed: 3)
        sim.sendStatus()
        XCTAssertEqual(written.count, 2)
        XCTAssertEqual(sim.faultStats.outDuplicated, 1)

        sim.setFaults(drop: 100, corrupt: 0, duplicate: 0, seed: 3)
        sim.receive(withCRC([0x01, 0x10, 0x00, 0x02, 0x00, 0x90, 0x01]))
        XCTAssertEqual(sim.faultStats.inDropped, 1)
        XCTAssertNotEqual(sim.state.threshold, 400)
    }

    func testPercentToPpm() {
        XCTAssertEqual(DeviceSimulator.ppm(0), 0)
        XCTAssertEqual(DeviceSimulator.ppm(30), 300_000)
        XCTAssertEqual(DeviceSimulator.ppm(100), 1_000_000)
        XCTAssertEqual(DeviceSimulator.ppm(250), 1_000_000)
        XCTAssertEqual(DeviceSimulator.ppm(-5), 0)
        XCTAssertEqual(DeviceSimulator.ppm(.nan), 0)
    }

    func testStateCountersTrackTraffic() {
        let sim = makeSim()
        sim.receive(withCRC([0x01, 0x10, 0x00, 0x02, 0x00, 0x90, 0x01]))
        XCTAssertEqual(sim.state.framesReceived, 1)
    }
}
