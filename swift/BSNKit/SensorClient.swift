import BSNCore

public struct Telemetry: Equatable, Sendable {
    public var seq: UInt8
    public var ppm: UInt16
    /// Sensor state name ("IDLE"... "COOLDOWN").
    public var state: String
    public var uptimeS: UInt32
}

public struct DeviceStatus: Equatable, Sendable {
    /// "major.minor" from the high and low byte of `fw_version`.
    public var firmware: String
    public var thresholdPpm: UInt16
    public var fanOn: Bool
}

/// What the device did with a delivered command (the result byte of its ACK).
public enum CommandResult: Equatable, Sendable {
    case applied
    case rejectedState  // not allowed in the current sensor state
    case rejectedValue  // a value the device never accepts
    case busy  // a log transfer is already running

    public init?(code: UInt8) {
        switch UInt32(code) {
        case BSN_RESULT_OK: self = .applied
        case BSN_RESULT_REJECTED_STATE: self = .rejectedState
        case BSN_RESULT_REJECTED_VALUE: self = .rejectedValue
        case BSN_RESULT_BUSY: self = .busy
        default: return nil
        }
    }

    public var text: String {
        switch self {
        case .applied: return "applied"
        case .rejectedState: return "rejected: not allowed in this state"
        case .rejectedValue: return "rejected: invalid value"
        case .busy: return "rejected: busy"
        }
    }
}

public struct CommandOutcome: Equatable, Sendable {
    public var name: String
    public var seq: UInt8
    public var delivered: Bool
    /// Set when `delivered`; nil when the retries ran out.
    public var result: CommandResult?

    public init(name: String, seq: UInt8, delivered: Bool, result: CommandResult?) {
        self.name = name
        self.seq = seq
        self.delivered = delivered
        self.result = result
    }

    /// "applied", "rejected: …" or "failed" (not delivered).
    public var text: String { delivered ? (result?.text ?? "delivered") : "failed" }
}

public struct LogEntry: Equatable, Sendable {
    public var uptimeS: UInt32
    public var from: String
    public var to: String
    public var ppm: UInt16
}

public enum LogDownloadState: Equatable, Sendable {
    case idle
    case downloading
    case done(count: Int)
    case failed(String)
}

public enum ClientLogResult: Equatable, Sendable {
    case complete([LogEntry])
    case tooLarge
    case failed
}

/// Swift wrapper over one `bsn_client` (C API only). Not thread safe: call from one queue.
/// Callbacks may fire from inside `onBytes`, `poll`, `reset` and `linkLost`.
public final class SensorClient {
    public var onTelemetry: ((Telemetry) -> Void)?
    public var onStatus: ((DeviceStatus) -> Void)?
    /// `seq` of the command, whether it was delivered, and the device's result when delivered
    /// (also fires for the log request).
    public var onOutcome: ((UInt8, Bool, CommandResult?) -> Void)?
    public var onLog: ((ClientLogResult) -> Void)?

    private var client: OpaquePointer?
    private let write: ([UInt8]) -> Void
    private let now: () -> UInt32

    public init(
        timeoutMs: UInt32, maxRetries: UInt8, now: @escaping () -> UInt32,
        write: @escaping ([UInt8]) -> Void
    ) {
        self.now = now
        self.write = write
        let ctx = Unmanaged.passUnretained(self).toOpaque()
        var cb = bsn_client_callbacks()
        cb.ctx = ctx
        cb.write = { ctx, data, len in
            guard let ctx else { return false }
            let me = Unmanaged<SensorClient>.fromOpaque(ctx).takeUnretainedValue()
            me.write(data.map { Array(UnsafeBufferPointer(start: $0, count: len)) } ?? [])
            return true
        }
        cb.now = { ctx in
            guard let ctx else { return 0 }
            return Unmanaged<SensorClient>.fromOpaque(ctx).takeUnretainedValue().now()
        }
        cb.on_telemetry = { ctx, seq, ppm, state, uptime in
            guard let ctx else { return }
            let me = Unmanaged<SensorClient>.fromOpaque(ctx).takeUnretainedValue()
            me.onTelemetry?(
                Telemetry(
                    seq: seq, ppm: ppm, state: String(cString: bsn_sensor_state_name(state)),
                    uptimeS: uptime))
        }
        cb.on_status = { ctx, fw, threshold, fan in
            guard let ctx else { return }
            let me = Unmanaged<SensorClient>.fromOpaque(ctx).takeUnretainedValue()
            me.onStatus?(
                DeviceStatus(
                    firmware: "\(fw >> 8).\(fw & 0xFF)", thresholdPpm: threshold, fanOn: fan))
        }
        cb.on_command_outcome = { ctx, seq, delivered, result in
            guard let ctx else { return }
            Unmanaged<SensorClient>.fromOpaque(ctx).takeUnretainedValue().onOutcome?(
                seq, delivered, delivered ? CommandResult(code: result) : nil)
        }
        cb.on_log = { ctx, result, data, len in
            guard let ctx else { return }
            let me = Unmanaged<SensorClient>.fromOpaque(ctx).takeUnretainedValue()
            switch result {
            case BSN_LOG_COMPLETE:
                let bytes = data.map { Array(UnsafeBufferPointer(start: $0, count: len)) } ?? []
                me.onLog?(.complete(SensorClient.parseLog(bytes)))
            case BSN_LOG_TOO_LARGE: me.onLog?(.tooLarge)
            default: me.onLog?(.failed)
            }
        }
        client = bsn_client_create(&cb, timeoutMs, maxRetries)
    }

    deinit { bsn_client_destroy(client) }

    /// Records in log order (oldest first), skipping any with an invalid state code.
    static func parseLog(_ bytes: [UInt8]) -> [LogEntry] {
        var entries: [LogEntry] = []
        bytes.withUnsafeBufferPointer { buf in
            for i in 0..<bsn_log_record_count(buf.count) {
                var r = bsn_log_record()
                guard bsn_log_record_at(buf.baseAddress, buf.count, i, &r) == BSN_OK else { continue }
                entries.append(
                    LogEntry(
                        uptimeS: r.uptime_s, from: String(cString: bsn_sensor_state_name(r.from_state)),
                        to: String(cString: bsn_sensor_state_name(r.to_state)), ppm: r.ppm))
            }
        }
        return entries
    }

    public func onBytes(_ bytes: [UInt8]) {
        _ = bytes.withUnsafeBufferPointer { bsn_client_on_bytes(client, $0.baseAddress, $0.count) }
    }
    public func poll() { _ = bsn_client_poll(client) }
    public func reset() { _ = bsn_client_reset(client) }
    public func linkLost() { _ = bsn_client_link_lost(client) }

    /// Each returns the command's SEQ, or nil if the client refused it (busy or invalid).
    public func setThreshold(_ ppm: UInt16) -> UInt8? {
        var seq: UInt8 = 0
        return bsn_client_set_threshold(client, ppm, &seq) == BSN_OK ? seq : nil
    }
    public func setFan(_ on: Bool) -> UInt8? {
        var seq: UInt8 = 0
        return bsn_client_set_fan(client, on, &seq) == BSN_OK ? seq : nil
    }
    public func silenceAlarm() -> UInt8? {
        var seq: UInt8 = 0
        return bsn_client_silence_alarm(client, &seq) == BSN_OK ? seq : nil
    }
    public func requestLog() -> UInt8? {
        var seq: UInt8 = 0
        return bsn_client_request_log(client, &seq) == BSN_OK ? seq : nil
    }
}
