import BSNKit
import CoreBluetooth
import Foundation

/// Thin CoreBluetooth adapter: moves bytes and events between `CBPeripheralManager` and the
/// `DeviceSimulator` (C++ core). Everything runs on the main queue, so no locking.
@MainActor
final class PeripheralController: NSObject, ObservableObject {
    // MARK: Published UI state
    @Published private(set) var bluetoothState: CBManagerState = .unknown
    @Published private(set) var isAdvertising = false
    @Published private(set) var isConnected = false
    @Published private(set) var attMTUValue: UInt16 = 23
    @Published private(set) var deviceState = DeviceState()
    @Published private(set) var faultStats = FaultStats()
    @Published private(set) var frameLog: [FrameLogEntry] = []
    @Published private(set) var queueDrops = 0

    @Published var ppm: Double = 120 {
        didSet { simulator.setReading(UInt16(ppm.rounded())) }
    }

    // Fault injection controls: a disabled toggle means 0%.
    @Published var dropEnabled = false { didSet { applyFaults() } }
    @Published var corruptEnabled = false { didSet { applyFaults() } }
    @Published var duplicateEnabled = false { didSet { applyFaults() } }
    @Published var dropPercent: Double = 30 { didSet { applyFaults() } }
    @Published var corruptPercent: Double = 10 { didSet { applyFaults() } }
    @Published var duplicatePercent: Double = 10 { didSet { applyFaults() } }
    /// Optional seed text; empty or invalid = 1. Changing it restarts the random sequence.
    @Published var seedText = "" { didSet { applyFaults() } }

    // MARK: Internals
    private var manager: CBPeripheralManager!
    private var simulator: DeviceSimulator!
    private var queue = NotifyQueue()
    private var timer: Timer?
    private var latestStatus: [UInt8]?
    private var serviceAdded = false
    private var telemetrySubscribers = Set<UUID>()
    private var responseSubscribers = Set<UUID>()

    private let startNs = DispatchTime.now().uptimeNanoseconds

    private let serviceUUID = CBUUID(string: GATT.service)
    private let telemetryChar = CBMutableCharacteristic(
        type: CBUUID(string: GATT.telemetry), properties: [.notify], value: nil,
        permissions: [])
    private let commandChar = CBMutableCharacteristic(
        type: CBUUID(string: GATT.command), properties: [.write, .writeWithoutResponse], value: nil,
        permissions: [.writeable])
    private let responseChar = CBMutableCharacteristic(
        type: CBUUID(string: GATT.response), properties: [.notify], value: nil, permissions: [])
    private let statusChar = CBMutableCharacteristic(
        type: CBUUID(string: GATT.status), properties: [.read], value: nil, permissions: [.readable])

    override init() {
        super.init()
        let start = startNs
        simulator = DeviceSimulator(
            now: { UInt32(truncatingIfNeeded: (DispatchTime.now().uptimeNanoseconds &- start) / 1_000_000) },
            write: { [weak self] bytes in
                // The core calls this synchronously from poll()/receive() on the main thread.
                MainActor.assumeIsolated { self?.route(bytes) }
            })
        simulator.setReading(UInt16(ppm))
        manager = CBPeripheralManager(delegate: self, queue: .main)
        let t = Timer(timeInterval: 0.010, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.tick() }
        }
        RunLoop.main.add(t, forMode: .common)
        timer = t
    }

    // MARK: Actions

    func clearLog() { simulator.clearFrameLog(); frameLog = [] }

    var bluetoothDescription: String {
        switch bluetoothState {
        case .poweredOn: return "On"
        case .poweredOff: return "Off"
        case .unauthorized: return "Not authorized (System Settings > Privacy > Bluetooth)"
        case .unsupported: return "Unsupported"
        case .resetting: return "Resetting"
        default: return "Unknown"
        }
    }

    // MARK: Core plumbing

    private func tick() {
        simulator.poll()
        // Publish only on change: assigning an equal value still re-renders SwiftUI views.
        let state = simulator.state
        if state != deviceState { deviceState = state }
        let faults = simulator.faultStats
        if faults != faultStats { faultStats = faults }
        let log = simulator.frameLog
        if log.count != frameLog.count || log.last != frameLog.last { frameLog = log }
        if queue.droppedCount != queueDrops { queueDrops = queue.droppedCount }
    }

    private func applyFaults() {
        guard simulator != nil else { return }
        let seed = UInt64(seedText.trimmingCharacters(in: .whitespaces)) ?? 1
        simulator.setFaults(
            drop: dropEnabled ? dropPercent : 0, corrupt: corruptEnabled ? corruptPercent : 0,
            duplicate: duplicateEnabled ? duplicatePercent : 0, seed: seed)
    }

    /// Outgoing frame from the core: pick the characteristic by TYPE, then notify or store.
    private func route(_ bytes: [UInt8]) {
        switch FrameRouter.route(bytes) {
        case .status?:
            latestStatus = bytes
        case let c?:
            // Nobody subscribed to that characteristic: CoreBluetooth would refuse the update
            // and stale frames would pile up in the queue, so drop it here.
            let subscribers = c == .telemetry ? telemetrySubscribers : responseSubscribers
            guard !subscribers.isEmpty else { return }
            queue.enqueue(c, bytes)
            drainQueue()
        case nil:
            break
        }
    }

    private func drainQueue() {
        queue.drain { characteristic, frame in
            let target = characteristic == .telemetry ? telemetryChar : responseChar
            return manager.updateValue(Data(frame), for: target, onSubscribedCentrals: nil)
        }
    }

    private func startAdvertisingIfReady() {
        guard manager.state == .poweredOn, serviceAdded, !manager.isAdvertising else { return }
        manager.startAdvertising([
            CBAdvertisementDataLocalNameKey: GATT.localName,
            CBAdvertisementDataServiceUUIDsKey: [serviceUUID],
        ])
    }

    private func subscribed(_ central: CBCentral, to characteristic: CBCharacteristic) {
        let wasIdle = telemetrySubscribers.isEmpty && responseSubscribers.isEmpty
        if characteristic.uuid == telemetryChar.uuid {
            telemetrySubscribers.insert(central.identifier)
        } else if characteristic.uuid == responseChar.uuid {
            responseSubscribers.insert(central.identifier)
        } else {
            return
        }
        // Only the first subscription starts a session; a second central does not reset it.
        if wasIdle {
            queue = NotifyQueue()
            simulator.connect()
        }
        let mtu = attMTU(maximumUpdateValueLength: central.maximumUpdateValueLength)
        simulator.setATTMTU(mtu)
        attMTUValue = mtu
        isConnected = true
    }

    private func unsubscribed(_ central: CBCentral, from characteristic: CBCharacteristic) {
        if characteristic.uuid == telemetryChar.uuid {
            telemetrySubscribers.remove(central.identifier)
        } else if characteristic.uuid == responseChar.uuid {
            responseSubscribers.remove(central.identifier)
        }
        if telemetrySubscribers.isEmpty && responseSubscribers.isEmpty { endSession() }
    }

    private func endSession() {
        telemetrySubscribers.removeAll()
        responseSubscribers.removeAll()
        if isConnected { simulator.disconnect() }
        isConnected = false
        attMTUValue = 23
        queue = NotifyQueue()
    }
}

extension PeripheralController: CBPeripheralManagerDelegate {
    nonisolated func peripheralManagerDidUpdateState(_ peripheral: CBPeripheralManager) {
        MainActor.assumeIsolated {
            bluetoothState = peripheral.state
            if peripheral.state == .poweredOn {
                if !serviceAdded {
                    let service = CBMutableService(type: serviceUUID, primary: true)
                    service.characteristics = [telemetryChar, commandChar, responseChar, statusChar]
                    peripheral.add(service)
                } else {
                    startAdvertisingIfReady()
                }
            } else {
                if peripheral.isAdvertising { peripheral.stopAdvertising() }
                isAdvertising = false
                // CoreBluetooth drops published services when Bluetooth turns off or resets:
                // add the service again on the next poweredOn.
                serviceAdded = false
                endSession()
            }
        }
    }

    nonisolated func peripheralManager(
        _ peripheral: CBPeripheralManager, didAdd service: CBService, error: Error?
    ) {
        MainActor.assumeIsolated {
            guard error == nil else {
                serviceAdded = false
                return
            }
            serviceAdded = true
            startAdvertisingIfReady()
        }
    }

    nonisolated func peripheralManagerDidStartAdvertising(
        _ peripheral: CBPeripheralManager, error: Error?
    ) {
        MainActor.assumeIsolated { isAdvertising = (error == nil) && peripheral.isAdvertising }
    }

    nonisolated func peripheralManager(
        _ peripheral: CBPeripheralManager, central: CBCentral,
        didSubscribeTo characteristic: CBCharacteristic
    ) {
        MainActor.assumeIsolated { subscribed(central, to: characteristic) }
    }

    nonisolated func peripheralManager(
        _ peripheral: CBPeripheralManager, central: CBCentral,
        didUnsubscribeFrom characteristic: CBCharacteristic
    ) {
        MainActor.assumeIsolated { unsubscribed(central, from: characteristic) }
    }

    nonisolated func peripheralManagerIsReady(toUpdateSubscribers peripheral: CBPeripheralManager) {
        MainActor.assumeIsolated { drainQueue() }
    }

    nonisolated func peripheralManager(
        _ peripheral: CBPeripheralManager, didReceiveRead request: CBATTRequest
    ) {
        MainActor.assumeIsolated {
            guard request.characteristic.uuid == statusChar.uuid else {
                peripheral.respond(to: request, withResult: .attributeNotFound)
                return
            }
            // A read at offset 0 asks the core for a fresh STATUS frame (threshold and fan may have
            // changed); continuation reads (offset > 0) reuse it so long reads stay consistent.
            if request.offset == 0 {
                latestStatus = nil
                simulator.sendStatus()
            }
            guard let status = latestStatus else {
                peripheral.respond(to: request, withResult: .unlikelyError)
                return
            }
            guard request.offset <= status.count else {
                peripheral.respond(to: request, withResult: .invalidOffset)
                return
            }
            request.value = Data(status[request.offset...])
            peripheral.respond(to: request, withResult: .success)
        }
    }

    nonisolated func peripheralManager(
        _ peripheral: CBPeripheralManager, didReceiveWrite requests: [CBATTRequest]
    ) {
        MainActor.assumeIsolated {
            for request in requests where request.characteristic.uuid == commandChar.uuid {
                if let value = request.value { simulator.receive([UInt8](value)) }
            }
            // Required for write-with-response; ignored for write-without-response.
            if let first = requests.first { peripheral.respond(to: first, withResult: .success) }
        }
    }
}
