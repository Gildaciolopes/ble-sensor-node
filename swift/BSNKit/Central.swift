import Foundation

/// Bluetooth radio state as the app sees it (mirrors `CBManagerState`, without importing it).
public enum CentralPower: Equatable, Sendable {
    case unknown, poweredOff, unauthorized, unsupported, poweredOn
}

/// Events a platform central (CoreBluetooth adapter or a test fake) reports to the controller.
public enum CentralEvent: Equatable, Sendable {
    case powerChanged(CentralPower)
    case discovered(peripheralID: UUID, name: String?)
    /// The one peripheral in use.
    case connected, connectFailed, disconnected
    /// Service and the 4 characteristics found, notify enabled.
    case servicesReady(maximumWriteLength: Int)
    case discoveryFailed
    /// `characteristic` is a GATT UUID string (`GATT.telemetry`, `GATT.response`, `GATT.status`).
    case valueUpdated(characteristic: String, value: [UInt8])
}

/// Thin platform adapter. No logic here: the connection machine decides what to call.
@MainActor public protocol CentralManaging: AnyObject {
    var onEvent: ((CentralEvent) -> Void)? { get set }
    var power: CentralPower { get }
    func startScan(service: String)
    func stopScan()
    func connect(peripheralID: UUID)
    func cancelConnection()
    /// Services, characteristics, enable notify.
    func discover()
    /// Write with response.
    func write(_ bytes: [UInt8], to characteristic: String)
    func read(_ characteristic: String)
}
