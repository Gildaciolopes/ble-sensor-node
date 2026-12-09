import Foundation

/// Drives one BLE central: platform events go through the core connection machine, the machine's
/// actions are executed on the `CentralManaging` adapter, and notifications feed the core client.
@MainActor public final class CentralController: ObservableObject {
    @Published public private(set) var power: CentralPower
    @Published public private(set) var state: String = "IDLE"
    @Published public private(set) var attempt: Int = 0
    @Published public private(set) var retryInMs: Int = 0
    @Published public private(set) var telemetry: Telemetry?
    @Published public private(set) var status: DeviceStatus?
    @Published public private(set) var commandInFlight: String?
    @Published public private(set) var lastOutcome: CommandOutcome?
    @Published public private(set) var logRecords: [LogEntry] = []
    @Published public private(set) var logState: LogDownloadState = .idle

    private let central: CentralManaging
    private let machine = ConnectionMachine()
    private var client: SensorClient!
    /// Last time given to `tick`, `connect` or `disconnect`; the client's clock.
    private var nowMs: UInt32 = 0
    private let clock: (() -> UInt32)?
    private var peripheralID: UUID?
    private var pendingCommand: (seq: UInt8, name: String)?
    private var logSeq: UInt8?
    private var logRefusedBusy = false  // the device ACKed the log request with BUSY
    /// Bytes that arrive while a client call is running (a client write can be answered
    /// synchronously). Fed to the client after that call returns, never re-entrantly.
    private var inboundQueue: [[UInt8]] = []
    private var inClient = false

    /// `clock`, when given, is read on every central event so callbacks between ticks see the
    /// current time; tests leave it nil and drive time through `tick(nowMs:)`.
    public init(
        central: CentralManaging, timeoutMs: UInt32 = 500, maxRetries: UInt8 = 5,
        clock: (() -> UInt32)? = nil
    ) {
        self.central = central
        self.clock = clock
        self.power = central.power
        client = SensorClient(
            timeoutMs: timeoutMs, maxRetries: maxRetries,
            now: { [unowned self] in MainActor.assumeIsolated { self.nowMs } },
            write: { [unowned self] bytes in
                MainActor.assumeIsolated { self.central.write(bytes, to: GATT.command) }
            })
        client.onTelemetry = { [unowned self] in self.telemetry = $0 }
        client.onStatus = { [unowned self] in self.status = $0 }
        client.onOutcome = { [unowned self] seq, delivered, result in
            self.handleOutcome(seq, delivered, result)
        }
        client.onLog = { [unowned self] in self.handleLog($0) }
        central.onEvent = { [weak self] event in
            MainActor.assumeIsolated { self?.handle(event) }
        }
    }

    // MARK: User intents

    /// Ignored unless Bluetooth is powered on (a scan would silently do nothing).
    public func connect(nowMs: UInt32) {
        self.nowMs = nowMs
        guard power == .poweredOn else { return }
        feed(.userConnect)
    }

    public func disconnect(nowMs: UInt32) {
        self.nowMs = nowMs
        feed(.userDisconnect)
    }

    public func setThreshold(_ ppm: UInt16) {
        sendCommand("SET_THRESHOLD \(ppm)") { $0.setThreshold(ppm) }
    }

    public func setFan(_ on: Bool) {
        sendCommand("SET_FAN \(on ? "ON" : "OFF")") { $0.setFan(on) }
    }

    public func silenceAlarm() {
        sendCommand("SILENCE_ALARM") { $0.silenceAlarm() }
    }

    public func downloadLog() {
        guard isReady, logState != .downloading, pendingCommand == nil else { return }
        var seq: UInt8?
        runClient {
            seq = client.requestLog()
        } then: {
            guard let seq else { return }
            logSeq = seq
            logRefusedBusy = false
            logRecords = []
            logState = .downloading
        }
    }

    /// Polls the machine (timeouts, backoff) and the client (retransmit timers).
    public func tick(nowMs: UInt32) {
        self.nowMs = nowMs
        execute(machine.poll(nowMs: nowMs))
        runClient { client.poll() }
        refreshInfo()
    }

    // MARK: Central events

    private func handle(_ event: CentralEvent) {
        if let clock { nowMs = clock() }
        switch event {
        case .powerChanged(let p):
            power = p
            if p != .poweredOn { feed(.bluetoothOff) }
        case .discovered(let id, _):
            let actions = machine.handle(.deviceFound, nowMs: nowMs)
            // Remember the ID only when the machine accepted the event (it moved to CONNECTING).
            if actions.contains(.connect) { peripheralID = id }
            execute(actions)
            refreshInfo()
        case .connected: feed(.connected)
        case .connectFailed: feed(.connectFailed)
        case .disconnected: feed(.linkLost)
        case .servicesReady: feed(.discoveryDone)
        case .discoveryFailed: feed(.discoveryFailed)
        case .valueUpdated(let characteristic, let value):
            guard isReady,
                [GATT.telemetry, GATT.response, GATT.status].contains(characteristic)
            else { return }
            receive(value)
        }
    }

    private func feed(_ event: ConnectionEvent) {
        execute(machine.handle(event, nowMs: nowMs))
        refreshInfo()
    }

    private func refreshInfo() {
        let info = machine.info(nowMs: nowMs)
        if state != info.state { state = info.state }
        if attempt != info.attempt { attempt = info.attempt }
        if retryInMs != info.retryInMs { retryInMs = info.retryInMs }
    }

    /// Executes actions in bit order: StopScan, CancelConnection, StartScan, Connect, Discover,
    /// ResetSession, LinkDown.
    private func execute(_ actions: ConnectionActions) {
        if actions.contains(.stopScan) { central.stopScan() }
        if actions.contains(.cancelConnection) { central.cancelConnection() }
        if actions.contains(.startScan) { central.startScan(service: GATT.service) }
        if actions.contains(.connect), let id = peripheralID { central.connect(peripheralID: id) }
        if actions.contains(.discover) { central.discover() }
        if actions.contains(.resetSession) {
            runClient { client.reset() }
            clearPending()
            central.read(GATT.status)
        }
        if actions.contains(.linkDown) {
            runClient { client.linkLost() }
            clearPending()
            // No live data without a link: do not show the last values as current.
            telemetry = nil
            status = nil
        }
    }

    private func clearPending() {
        pendingCommand = nil
        logSeq = nil
        commandInFlight = nil
    }

    // MARK: Client

    private func sendCommand(_ name: String, _ send: (SensorClient) -> UInt8?) {
        guard isReady, pendingCommand == nil, logState != .downloading else { return }
        var seq: UInt8?
        runClient {
            seq = send(client)
        } then: {
            // Runs before replies queued during the send are fed, so a fast ACK finds its command.
            guard let seq else { return }
            pendingCommand = (seq, name)
            commandInFlight = name
        }
    }

    /// The machine's own state, current even in the middle of executing actions.
    private var isReady: Bool { machine.info(nowMs: nowMs).state == "READY" }

    /// Runs a client call, `then` (bookkeeping), then feeds the bytes that arrived during it.
    private func runClient(_ body: () -> Void, then: () -> Void = {}) {
        let nested = inClient
        inClient = true
        body()
        then()
        if !nested { drainInbound() }
    }

    private func receive(_ bytes: [UInt8]) {
        if inClient {
            inboundQueue.append(bytes)
        } else {
            runClient { client.onBytes(bytes) }
        }
    }

    private func drainInbound() {
        while !inboundQueue.isEmpty { client.onBytes(inboundQueue.removeFirst()) }
        inClient = false
    }

    private func handleOutcome(_ seq: UInt8, _ delivered: Bool, _ result: CommandResult?) {
        if seq == logSeq {  // the log request: `handleLog` reports the result
            logRefusedBusy = result == .busy
            return
        }
        guard let pending = pendingCommand, pending.seq == seq else { return }
        pendingCommand = nil
        commandInFlight = nil
        lastOutcome = CommandOutcome(name: pending.name, seq: seq, delivered: delivered, result: result)
        if delivered { central.read(GATT.status) }
    }

    private func handleLog(_ result: ClientLogResult) {
        logSeq = nil
        switch result {
        case .complete(let entries):
            logRecords = entries
            logState = .done(count: entries.count)
        case .tooLarge: logState = .failed("log too large")
        case .failed: logState = .failed(logRefusedBusy ? "device busy" : "transfer failed")
        }
    }
}
