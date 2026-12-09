import BSNKit
import CoreBluetooth
import Foundation

/// Thin CoreBluetooth adapter: forwards `CBCentralManager` / `CBPeripheral` callbacks as
/// `CentralEvent`s and executes `CentralManaging` commands. No decisions live here; the
/// connection machine and client are driven by `CentralController` (C++ core). Everything runs
/// on the main queue, so no locking.
@MainActor
final class CoreBluetoothCentral: NSObject, CentralManaging {
    var onEvent: ((CentralEvent) -> Void)?
    private(set) var power: CentralPower = .unknown

    private var manager: CBCentralManager!
    private var seen: [UUID: CBPeripheral] = [:]
    private var peripheral: CBPeripheral?
    private var characteristics: [String: CBCharacteristic] = [:]
    private var pendingNotify = Set<String>()

    private let serviceUUID = CBUUID(string: GATT.service)
    private let wantedUUIDs = [GATT.telemetry, GATT.command, GATT.response, GATT.status]

    override init() {
        super.init()
        manager = CBCentralManager(delegate: self, queue: .main)
    }

    // MARK: CentralManaging

    func startScan(service: String) {
        manager.scanForPeripherals(
            withServices: [CBUUID(string: service)],
            options: [CBCentralManagerScanOptionAllowDuplicatesKey: false])
    }

    func stopScan() {
        manager.stopScan()
    }

    func connect(peripheralID: UUID) {
        guard let target = seen[peripheralID] else {
            onEvent?(.connectFailed)
            return
        }
        peripheral = target
        target.delegate = self
        manager.connect(target, options: nil)
    }

    func cancelConnection() {
        if let peripheral { manager.cancelPeripheralConnection(peripheral) }
        resetLink()
    }

    func discover() {
        guard let peripheral else {
            onEvent?(.discoveryFailed)
            return
        }
        characteristics = [:]
        pendingNotify = []
        peripheral.discoverServices([serviceUUID])
    }

    func write(_ bytes: [UInt8], to characteristic: String) {
        guard let peripheral, let ch = characteristics[characteristic.uppercased()] else { return }
        peripheral.writeValue(Data(bytes), for: ch, type: .withResponse)
    }

    func read(_ characteristic: String) {
        guard let peripheral, let ch = characteristics[characteristic.uppercased()] else { return }
        peripheral.readValue(for: ch)
    }

    // MARK: Helpers

    private func resetLink() {
        peripheral = nil
        characteristics = [:]
        pendingNotify = []
    }

    private static func map(_ state: CBManagerState) -> CentralPower {
        switch state {
        case .poweredOn: return .poweredOn
        case .poweredOff: return .poweredOff
        case .unauthorized: return .unauthorized
        case .unsupported: return .unsupported
        default: return .unknown
        }
    }
}

extension CoreBluetoothCentral: CBCentralManagerDelegate {
    nonisolated func centralManagerDidUpdateState(_ central: CBCentralManager) {
        MainActor.assumeIsolated {
            power = Self.map(central.state)
            if power != .poweredOn {
                // CoreBluetooth invalidates every peripheral object when it powers off or resets.
                resetLink()
                seen.removeAll()
            }
            onEvent?(.powerChanged(power))
        }
    }

    nonisolated func centralManager(
        _ central: CBCentralManager, didDiscover discovered: CBPeripheral,
        advertisementData: [String: Any], rssi RSSI: NSNumber
    ) {
        MainActor.assumeIsolated {
            seen[discovered.identifier] = discovered
            let name = (advertisementData[CBAdvertisementDataLocalNameKey] as? String) ?? discovered.name
            onEvent?(.discovered(peripheralID: discovered.identifier, name: name))
        }
    }

    nonisolated func centralManager(_ central: CBCentralManager, didConnect connected: CBPeripheral) {
        MainActor.assumeIsolated {
            guard connected === peripheral else { return }
            onEvent?(.connected)
        }
    }

    nonisolated func centralManager(
        _ central: CBCentralManager, didFailToConnect failed: CBPeripheral, error: Error?
    ) {
        MainActor.assumeIsolated {
            guard failed === peripheral else { return }
            resetLink()
            onEvent?(.connectFailed)
        }
    }

    nonisolated func centralManager(
        _ central: CBCentralManager, didDisconnectPeripheral gone: CBPeripheral, error: Error?
    ) {
        MainActor.assumeIsolated {
            // Ignore the late disconnect of a link we cancelled: either another peripheral is in
            // use now, or the same one is already being connected again.
            guard gone === peripheral, gone.state != .connecting, gone.state != .connected else { return }
            resetLink()
            onEvent?(.disconnected)
        }
    }
}

extension CoreBluetoothCentral: CBPeripheralDelegate {
    nonisolated func peripheral(_ peripheral: CBPeripheral, didDiscoverServices error: Error?) {
        MainActor.assumeIsolated {
            guard peripheral === self.peripheral else { return }
            guard error == nil,
                let service = peripheral.services?.first(where: { $0.uuid == serviceUUID })
            else {
                onEvent?(.discoveryFailed)
                return
            }
            peripheral.discoverCharacteristics(wantedUUIDs.map { CBUUID(string: $0) }, for: service)
        }
    }

    nonisolated func peripheral(
        _ peripheral: CBPeripheral, didDiscoverCharacteristicsFor service: CBService, error: Error?
    ) {
        MainActor.assumeIsolated {
            guard peripheral === self.peripheral else { return }
            var found: [String: CBCharacteristic] = [:]
            for ch in service.characteristics ?? [] { found[ch.uuid.uuidString.uppercased()] = ch }
            guard error == nil, wantedUUIDs.allSatisfy({ found[$0] != nil }) else {
                onEvent?(.discoveryFailed)
                return
            }
            characteristics = found
            pendingNotify = [GATT.telemetry, GATT.response]
            for uuid in pendingNotify {
                if let ch = found[uuid] { peripheral.setNotifyValue(true, for: ch) }
            }
        }
    }

    nonisolated func peripheral(
        _ peripheral: CBPeripheral, didUpdateNotificationStateFor characteristic: CBCharacteristic,
        error: Error?
    ) {
        MainActor.assumeIsolated {
            guard peripheral === self.peripheral else { return }
            guard error == nil, characteristic.isNotifying else {
                if !pendingNotify.isEmpty {
                    pendingNotify = []
                    onEvent?(.discoveryFailed)
                }
                return
            }
            guard pendingNotify.remove(characteristic.uuid.uuidString.uppercased()) != nil,
                pendingNotify.isEmpty
            else { return }
            onEvent?(
                .servicesReady(
                    maximumWriteLength: peripheral.maximumWriteValueLength(for: .withResponse)))
        }
    }

    /// When the device app stops (for example sim-macos quits), the Mac keeps the BLE link up
    /// and only removes the GATT service: no disconnect arrives. A removed service means the
    /// device is gone, so drop the link and report it as lost.
    nonisolated func peripheral(_ peripheral: CBPeripheral, didModifyServices invalidated: [CBService]) {
        MainActor.assumeIsolated {
            guard peripheral === self.peripheral, invalidated.contains(where: { $0.uuid == serviceUUID })
            else { return }
            manager.cancelPeripheralConnection(peripheral)
            resetLink()
            onEvent?(.disconnected)
        }
    }

    nonisolated func peripheral(
        _ peripheral: CBPeripheral, didUpdateValueFor characteristic: CBCharacteristic, error: Error?
    ) {
        MainActor.assumeIsolated {
            guard peripheral === self.peripheral, error == nil, let data = characteristic.value else {
                return
            }
            onEvent?(
                .valueUpdated(
                    characteristic: characteristic.uuid.uuidString.uppercased(), value: [UInt8](data)))
        }
    }
}
