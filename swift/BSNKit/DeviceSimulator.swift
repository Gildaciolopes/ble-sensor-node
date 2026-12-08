import BSNCore
import Foundation

/// Swift mirror of `bsn_device_state`.
public struct DeviceState: Equatable, Sendable {
    public var state: UInt8 = 0
    public var ppm: UInt16 = 0
    public var threshold: UInt16 = 0
    public var buzzerOn = false
    public var fanOn = false
    public var uptimeSeconds: UInt32 = 0
    public var logRecords: UInt32 = 0
    public var rejectedCommands: UInt32 = 0
    public var rejectedGetLog: UInt32 = 0
    public var logTransferActive = false
}

public struct FrameLogEntry: Equatable, Sendable {
    public enum Direction: Sendable { case incoming, outgoing }
    public let direction: Direction
    public let timestampMs: UInt32
    /// `bsn_format_frame` line, or a hex dump when the bytes are not exactly one valid frame.
    public let line: String
    public let bytes: [UInt8]
}

/// Swift wrapper over one `bsn_device` (C API only). Not thread safe: call from one queue.
public final class DeviceSimulator {
    public static let frameLogCapacity = 200

    public private(set) var frameLog: [FrameLogEntry] = []

    private var device: OpaquePointer?
    private let now: () -> UInt32
    private let write: ([UInt8]) -> Void

    /// Uses the core's default config. `write` receives each complete outgoing frame; `now` is
    /// the millisecond clock injected into the core.
    public init(now: @escaping () -> UInt32, write: @escaping ([UInt8]) -> Void) {
        self.now = now
        self.write = write
        var cfg = bsn_device_config()
        bsn_device_config_default(&cfg)
        let ctx = Unmanaged.passUnretained(self).toOpaque()
        device = bsn_device_create(
            &cfg,
            { ctx, data, len in
                guard let ctx else { return false }
                let me = Unmanaged<DeviceSimulator>.fromOpaque(ctx).takeUnretainedValue()
                let bytes = data.map { Array(UnsafeBufferPointer(start: $0, count: len)) } ?? []
                me.emit(bytes)
                return true
            },
            { ctx in
                guard let ctx else { return 0 }
                return Unmanaged<DeviceSimulator>.fromOpaque(ctx).takeUnretainedValue().now()
            },
            ctx)
    }

    deinit { bsn_device_destroy(device) }

    // MARK: Inputs

    public func setReading(_ ppm: UInt16) { _ = bsn_device_set_reading(device, ppm) }
    public func poll() { _ = bsn_device_poll(device) }
    public func setATTMTU(_ mtu: UInt16) { _ = bsn_device_set_att_mtu(device, mtu) }
    public func sendStatus() { _ = bsn_device_send_status(device) }

    /// Bytes written to the command characteristic.
    public func receive(_ bytes: [UInt8]) {
        record(.incoming, bytes)
        _ = bytes.withUnsafeBufferPointer { bsn_device_on_bytes(device, $0.baseAddress, $0.count) }
    }

    /// A central connected. The core has no connect call: `bsn_device_on_disconnect` resets the
    /// link session (parser, reliability, log transfer), which is what a fresh connection needs.
    public func connect() { _ = bsn_device_on_disconnect(device) }

    /// The central disconnected: drop session state.
    public func disconnect() { _ = bsn_device_on_disconnect(device) }

    public var state: DeviceState {
        var s = bsn_device_state()
        guard bsn_device_get_state(device, &s) == BSN_OK else { return DeviceState() }
        return DeviceState(
            state: s.state, ppm: s.ppm, threshold: s.threshold_ppm, buzzerOn: s.buzzer_on,
            fanOn: s.fan_on, uptimeSeconds: s.uptime_s, logRecords: s.log_records,
            rejectedCommands: s.rejected_commands, rejectedGetLog: s.rejected_get_log,
            logTransferActive: s.log_transfer_active)
    }

    // MARK: Internals

    fileprivate func emit(_ bytes: [UInt8]) {
        record(.outgoing, bytes)
        write(bytes)
    }

    private func record(_ direction: FrameLogEntry.Direction, _ bytes: [UInt8]) {
        let entry = FrameLogEntry(
            direction: direction, timestampMs: now(), line: Self.format(bytes), bytes: bytes)
        frameLog.append(entry)
        if frameLog.count > Self.frameLogCapacity {
            frameLog.removeFirst(frameLog.count - Self.frameLogCapacity)
        }
    }

    static func format(_ bytes: [UInt8]) -> String {
        var buf = [CChar](repeating: 0, count: 1100)
        let n = bytes.withUnsafeBufferPointer {
            bsn_format_frame($0.baseAddress, $0.count, &buf, buf.count)
        }
        if n > 0 { return String(cString: buf) }
        return "raw " + bytes.map { String(format: "%02X", $0) }.joined(separator: " ")
    }
}
