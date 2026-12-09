import BSNCore

/// Swift mirror of the connection events (`bsn_conn_event`).
public enum ConnectionEvent: Sendable {
    case userConnect, userDisconnect, deviceFound, connected, connectFailed
    case discoveryDone, discoveryFailed, linkLost, bluetoothOff

    var raw: bsn_conn_event {
        switch self {
        case .userConnect: return BSN_CONN_USER_CONNECT
        case .userDisconnect: return BSN_CONN_USER_DISCONNECT
        case .deviceFound: return BSN_CONN_DEVICE_FOUND
        case .connected: return BSN_CONN_CONNECTED
        case .connectFailed: return BSN_CONN_CONNECT_FAILED
        case .discoveryDone: return BSN_CONN_DISCOVERY_DONE
        case .discoveryFailed: return BSN_CONN_DISCOVERY_FAILED
        case .linkLost: return BSN_CONN_LINK_LOST
        case .bluetoothOff: return BSN_CONN_BLUETOOTH_OFF
        }
    }
}

/// Things the platform must do, returned by the machine (bit order = execution order).
public struct ConnectionActions: OptionSet, Sendable {
    public let rawValue: UInt8
    public init(rawValue: UInt8) { self.rawValue = rawValue }

    public static let stopScan = ConnectionActions(rawValue: 1)
    public static let cancelConnection = ConnectionActions(rawValue: 2)
    public static let startScan = ConnectionActions(rawValue: 4)
    public static let connect = ConnectionActions(rawValue: 8)
    public static let discover = ConnectionActions(rawValue: 16)
    public static let resetSession = ConnectionActions(rawValue: 32)
    public static let linkDown = ConnectionActions(rawValue: 64)
}

public struct ConnectionInfo: Equatable, Sendable {
    public var state: String
    public var attempt: Int
    public var retryInMs: Int
    public var rejectedEvents: Int
}

/// Swift wrapper over one `bsn_conn` (C API only).
public final class ConnectionMachine {
    private var conn: OpaquePointer?

    public init() { conn = bsn_conn_create() }
    deinit { bsn_conn_destroy(conn) }

    @discardableResult
    public func handle(_ event: ConnectionEvent, nowMs: UInt32) -> ConnectionActions {
        var bits: UInt8 = 0
        _ = bsn_conn_handle_event(conn, event.raw, nowMs, &bits)
        return ConnectionActions(rawValue: bits)
    }

    @discardableResult
    public func poll(nowMs: UInt32) -> ConnectionActions {
        var bits: UInt8 = 0
        _ = bsn_conn_poll(conn, nowMs, &bits)
        return ConnectionActions(rawValue: bits)
    }

    public func info(nowMs: UInt32) -> ConnectionInfo {
        var i = bsn_conn_info()
        guard bsn_conn_get_info(conn, nowMs, &i) == BSN_OK else {
            return ConnectionInfo(state: "?", attempt: 0, retryInMs: 0, rejectedEvents: 0)
        }
        return ConnectionInfo(
            state: String(cString: bsn_conn_state_name(i.state)), attempt: Int(i.attempt),
            retryInMs: Int(i.retry_in_ms), rejectedEvents: Int(i.rejected_events))
    }
}
