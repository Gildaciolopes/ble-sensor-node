/// Device-to-app notify characteristics a frame can be sent on.
public enum Characteristic: Equatable, Sendable {
    case telemetry
    case response
    case status
}

/// Chooses the characteristic for an outgoing frame by its TYPE byte (docs/protocol.md).
public enum FrameRouter {
    static let typeOffset = 2

    public static func route(_ frame: [UInt8]) -> Characteristic? {
        guard frame.count > typeOffset else { return nil }
        switch frame[typeOffset] {
        case 0x01: return .telemetry
        case 0x02: return .status
        case 0x7E, 0x7F, 0x20: return .response  // ACK, NACK, LOG_CHUNK
        default: return nil
        }
    }
}

/// ATT_MTU from CoreBluetooth's `maximumUpdateValueLength` (ATT_MTU - 3), clamped to 23...517.
public func attMTU(maximumUpdateValueLength: Int) -> UInt16 {
    UInt16(min(max(maximumUpdateValueLength + 3, 23), 517))
}
