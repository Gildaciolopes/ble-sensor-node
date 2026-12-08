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
    /// Reliable frames sent, resends, valid frames parsed.
    public var framesSent: UInt32 = 0
    public var retransmissions: UInt32 = 0
    public var framesReceived: UInt32 = 0

    public init() {}
}

/// Swift mirror of `bsn_fault_stats`.
public struct FaultStats: Equatable, Sendable {
    public var outDropped: UInt32 = 0
    public var outCorrupted: UInt32 = 0
    public var outDuplicated: UInt32 = 0
    public var inDropped: UInt32 = 0
    public var inCorrupted: UInt32 = 0
    public var inDuplicated: UInt32 = 0

    public init() {}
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
    public func poll() {
        let before = faultStats
        _ = bsn_device_poll(device)
        noteFaults(since: before)
    }
    public func setATTMTU(_ mtu: UInt16) { _ = bsn_device_set_att_mtu(device, mtu) }
    public func clearFrameLog() { frameLog.removeAll() }
    public func sendStatus() {
        let before = faultStats
        _ = bsn_device_send_status(device)
        noteFaults(since: before)
    }

    /// Bytes written to the command characteristic.
    public func receive(_ bytes: [UInt8]) {
        let before = faultStats
        record(.incoming, bytes)
        _ = bytes.withUnsafeBufferPointer { bsn_device_on_bytes(device, $0.baseAddress, $0.count) }
        noteFaults(since: before)
    }

    /// A central connected. The core has no connect call: `bsn_device_on_disconnect` resets the
    /// link session (parser, reliability, log transfer), which is what a fresh connection needs.
    public func connect() { _ = bsn_device_on_disconnect(device) }

    /// The central disconnected: drop session state.
    public func disconnect() { _ = bsn_device_on_disconnect(device) }

    public var state: DeviceState {
        var s = bsn_device_state()
        guard bsn_device_get_state(device, &s) == BSN_OK else { return DeviceState() }
        var r = DeviceState()
        r.state = s.state; r.ppm = s.ppm; r.threshold = s.threshold_ppm
        r.buzzerOn = s.buzzer_on; r.fanOn = s.fan_on; r.uptimeSeconds = s.uptime_s
        r.logRecords = s.log_records; r.rejectedCommands = s.rejected_commands
        r.rejectedGetLog = s.rejected_get_log; r.logTransferActive = s.log_transfer_active
        r.framesSent = s.frames_sent; r.retransmissions = s.retransmissions
        r.framesReceived = s.frames_received
        return r
    }

    /// Seeded fault injection on the device link. Percentages are 0...100 (clamped) and become
    /// ppm. Restarts the random sequence and clears `faultStats`. All zero = clean link.
    public func setFaults(drop: Double, corrupt: Double, duplicate: Double, seed: UInt64 = 1) {
        var f = bsn_faults(
            drop_ppm: Self.ppm(drop), corrupt_ppm: Self.ppm(corrupt),
            duplicate_ppm: Self.ppm(duplicate), seed: seed)
        _ = bsn_device_set_faults(device, &f)
    }

    public func clearFaults() { setFaults(drop: 0, corrupt: 0, duplicate: 0) }

    public var faultStats: FaultStats {
        var s = bsn_fault_stats()
        guard bsn_device_get_fault_stats(device, &s) == BSN_OK else { return FaultStats() }
        var r = FaultStats()
        r.outDropped = s.out_dropped; r.outCorrupted = s.out_corrupted
        r.outDuplicated = s.out_duplicated; r.inDropped = s.in_dropped
        r.inCorrupted = s.in_corrupted; r.inDuplicated = s.in_duplicated
        return r
    }

    static func ppm(_ percent: Double) -> UInt32 {
        guard percent.isFinite else { return 0 }
        return UInt32((min(max(percent, 0), 100) * 10_000).rounded())
    }

    // MARK: Internals

    fileprivate func emit(_ bytes: [UInt8]) {
        record(.outgoing, bytes)
        write(bytes)
    }

    /// Adds a marker line for every fault the injector applied since `before`, so the frame log
    /// shows packets that were dropped (and therefore never logged), corrupted or duplicated.
    private func noteFaults(since before: FaultStats) {
        let after = faultStats
        let marks: [(FrameLogEntry.Direction, UInt32, String)] = [
            (.outgoing, after.outDropped &- before.outDropped, "FAULT dropped outgoing packet"),
            (.outgoing, after.outCorrupted &- before.outCorrupted, "FAULT corrupted outgoing packet (1 bit)"),
            (.outgoing, after.outDuplicated &- before.outDuplicated, "FAULT duplicated outgoing packet"),
            (.incoming, after.inDropped &- before.inDropped, "FAULT dropped incoming packet"),
            (.incoming, after.inCorrupted &- before.inCorrupted, "FAULT corrupted incoming packet (1 bit)"),
            (.incoming, after.inDuplicated &- before.inDuplicated, "FAULT duplicated incoming packet"),
        ]
        for (direction, count, line) in marks where count > 0 {
            for _ in 0..<count {
                append(FrameLogEntry(direction: direction, timestampMs: now(), line: line, bytes: []))
            }
        }
    }

    private func append(_ entry: FrameLogEntry) {
        frameLog.append(entry)
        if frameLog.count > Self.frameLogCapacity {
            frameLog.removeFirst(frameLog.count - Self.frameLogCapacity)
        }
    }

    private func record(_ direction: FrameLogEntry.Direction, _ bytes: [UInt8]) {
        let entry = FrameLogEntry(
            direction: direction, timestampMs: now(), line: Self.format(bytes), bytes: bytes)
        append(entry)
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
