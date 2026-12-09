import Foundation

@testable import BSNKit

/// Scriptable `CentralManaging`. Records every call; optionally wired to a `DeviceSimulator` so
/// writes to `command` reach a real `bsn_device` and its frames come back as `valueUpdated`.
@MainActor final class FakeCentral: CentralManaging {
    var onEvent: ((CentralEvent) -> Void)?
    var power: CentralPower = .poweredOn

    // Recorded calls.
    private(set) var startScanCount = 0
    private(set) var stopScanCount = 0
    private(set) var cancelCount = 0
    private(set) var discoverCount = 0
    private(set) var connectIDs: [UUID] = []
    private(set) var writes: [(characteristic: String, bytes: [UInt8])] = []
    private(set) var reads: [String] = []
    /// Response frames (ACK/NACK/LOG_CHUNK) the device produced while linked.
    var responseFrames: [[UInt8]] = []

    // Device side.
    var device: DeviceSimulator?
    /// ATT_MTU applied to the device when the link comes up.
    var attMTU: UInt16 = 247
    /// When true, writes to `command` are recorded but never reach the device.
    var dropWrites = false
    /// When true, device frames are held (see `deliverHeld`) instead of delivered at once.
    var holdDeviceOutput = false
    private(set) var held: [(String, [UInt8])] = []
    private var linked = false
    private var flushing = false

    let peripheralID = UUID()

    // MARK: CentralManaging

    func startScan(service: String) { startScanCount += 1 }
    func stopScan() { stopScanCount += 1 }
    func connect(peripheralID: UUID) { connectIDs.append(peripheralID) }
    func cancelConnection() { cancelCount += 1 }
    func discover() { discoverCount += 1 }

    func write(_ bytes: [UInt8], to characteristic: String) {
        writes.append((characteristic, bytes))
        guard !dropWrites, characteristic == GATT.command else { return }
        device?.receive(bytes)
        flush()
    }

    func read(_ characteristic: String) {
        reads.append(characteristic)
        // The device answers a STATUS read with a STATUS frame.
        if characteristic == GATT.status, linked {
            device?.sendStatus()
            flush()
        }
    }

    // MARK: Scripting

    func emit(_ event: CentralEvent) { onEvent?(event) }

    /// Device found, connected, services ready: the link is up.
    func bringLinkUp(maximumWriteLength: Int = 20) {
        emit(.discovered(peripheralID: peripheralID, name: GATT.localName))
        emit(.connected)
        device?.setATTMTU(attMTU)
        device?.connect()
        linked = true
        emit(.servicesReady(maximumWriteLength: maximumWriteLength))
    }

    /// The link drops (device side forgets the session too).
    func dropLink() {
        linked = false
        held.removeAll()
        device?.disconnect()
        emit(.disconnected)
    }

    /// Frames from the wired device.
    func deviceOutput(_ frame: [UInt8]) {
        guard linked, let route = FrameRouter.route(frame) else { return }
        let uuid: String
        switch route {
        case .telemetry: uuid = GATT.telemetry
        case .response:
            uuid = GATT.response
            responseFrames.append(frame)
        case .status: uuid = GATT.status
        }
        held.append((uuid, frame))
    }

    /// Delivers queued device frames unless output is being held. Device frames are never
    /// delivered from inside the device's own write callback (real BLE is asynchronous): the
    /// test rig and the fake's own entry points call this after the device call returns.
    func flush() {
        guard !holdDeviceOutput, !flushing else { return }
        flushing = true
        defer { flushing = false }
        while !holdDeviceOutput, !held.isEmpty {
            let (uuid, frame) = held.removeFirst()
            emit(.valueUpdated(characteristic: uuid, value: frame))
        }
    }

    /// Delivers up to `count` held frames (all when nil).
    func deliverHeld(_ count: Int? = nil) {
        let n = min(count ?? held.count, held.count)
        for _ in 0..<n {
            let (uuid, frame) = held.removeFirst()
            emit(.valueUpdated(characteristic: uuid, value: frame))
        }
    }

    var commandWrites: [[UInt8]] { writes.filter { $0.characteristic == GATT.command }.map(\.bytes) }
}
