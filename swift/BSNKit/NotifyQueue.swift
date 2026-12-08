/// FIFO of pending notifications, drained when the BLE stack is ready to send again.
///
/// The bound (`capacity`) is hard for telemetry and soft for response/status frames: those are
/// never dropped, so a queue full of them still grows. Telemetry is lossy by design (the next
/// sample supersedes it); ACK/NACK/LOG_CHUNK/STATUS carry protocol state.
public struct NotifyQueue {
    public typealias Entry = (characteristic: Characteristic, frame: [UInt8])

    public static let defaultCapacity = 64

    public let capacity: Int
    private var entries: [Entry] = []
    public private(set) var droppedCount = 0

    public init(capacity: Int = NotifyQueue.defaultCapacity) {
        self.capacity = capacity
    }

    public var count: Int { entries.count }
    public var isEmpty: Bool { entries.isEmpty }
    public var snapshot: [Entry] { entries }

    /// Appends an entry. When full: a telemetry entry drops the oldest queued telemetry, or
    /// itself if none is queued; a response/status entry is always appended (soft bound).
    public mutating func enqueue(_ characteristic: Characteristic, _ frame: [UInt8]) {
        if entries.count >= capacity {
            if let i = entries.firstIndex(where: { $0.characteristic == .telemetry }) {
                entries.remove(at: i)
                droppedCount += 1
            } else if characteristic == .telemetry {
                droppedCount += 1
                return
            }
        }
        entries.append((characteristic, frame))
    }

    /// Sends entries in order until `send` returns false; that entry stays at the head.
    public mutating func drain(using send: (Characteristic, [UInt8]) -> Bool) {
        while let head = entries.first {
            guard send(head.characteristic, head.frame) else { return }
            entries.removeFirst()
        }
    }
}
