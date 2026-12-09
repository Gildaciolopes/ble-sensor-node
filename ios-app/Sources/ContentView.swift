import BSNKit
import SwiftUI

struct ContentView: View {
    @EnvironmentObject private var controller: CentralController
    @State private var threshold = 300.0
    @State private var timer: Timer?
    private func nowMs() -> UInt32 { AppClock.nowMs() }

    private var canCommand: Bool {
        controller.state == "READY" && controller.commandInFlight == nil
    }

    var body: some View {
        NavigationStack {
            Form {
                connectionSection
                readingSection
                controlsSection
                statusSection
                logSection
            }
            .navigationTitle("BSN Monitor")
        }
        .onAppear {
            guard timer == nil else { return }
            let t = Timer(timeInterval: 0.01, repeats: true) { [controller] _ in
                MainActor.assumeIsolated { controller.tick(nowMs: AppClock.nowMs()) }
            }
            // .common keeps ticking while a list is being scrolled (tracking run-loop mode).
            RunLoop.main.add(t, forMode: .common)
            timer = t
        }
        .onDisappear {
            timer?.invalidate()
            timer = nil
        }
    }

    private var powerText: String {
        switch controller.power {
        case .poweredOn: return "On"
        case .poweredOff: return "Off"
        case .unauthorized: return "Not authorized"
        case .unsupported: return "Unsupported"
        case .unknown: return "Unknown"
        }
    }

    private var connectionSection: some View {
        Section("Connection") {
            LabeledContent("Bluetooth", value: powerText)
            LabeledContent("State") { Text(controller.state).accessibilityIdentifier("conn.state") }
            LabeledContent("Attempt") {
                Text("\(controller.attempt)").accessibilityIdentifier("conn.attempt")
            }
            if controller.state == "RECONNECT_WAIT" {
                LabeledContent(
                    "Retry in", value: String(format: "%.1f s", Double(controller.retryInMs) / 1000))
            }
            if controller.state == "IDLE" {
                Button("Connect") { controller.connect(nowMs: nowMs()) }
                    .accessibilityIdentifier("btn.connect")
                    .disabled(controller.power != .poweredOn)
                if controller.power != .poweredOn {
                    Text("Turn Bluetooth on and allow access to connect.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
            } else {
                Button("Disconnect", role: .destructive) { controller.disconnect(nowMs: nowMs()) }
                    .accessibilityIdentifier("btn.disconnect")
            }
        }
    }

    private var readingSection: some View {
        Section("Live reading") {
            if let t = controller.telemetry {
                HStack(alignment: .firstTextBaseline) {
                    Text("\(t.ppm)")
                        .font(.system(size: 56, weight: .bold, design: .rounded))
                        .monospacedDigit()
                        .accessibilityIdentifier("reading.ppm")
                    Text("ppm").foregroundStyle(.secondary)
                    Spacer()
                    Text(t.state)
                        .font(.caption.bold())
                        .padding(.horizontal, 8).padding(.vertical, 4)
                        .background(badgeColor(t.state).opacity(0.2), in: Capsule())
                        .foregroundStyle(badgeColor(t.state))
                        .accessibilityIdentifier("reading.state")
                }
                LabeledContent("Uptime", value: "\(t.uptimeS) s")
            } else {
                Text("No data").foregroundStyle(.secondary)
            }
        }
    }

    private func badgeColor(_ state: String) -> Color {
        switch state {
        case "ALARM": return .red
        case "VENTING", "COOLDOWN": return .orange
        case "MONITORING": return .green
        default: return .gray
        }
    }

    private var controlsSection: some View {
        Section("Controls") {
            Stepper(value: $threshold, in: 50...1000, step: 10) {
                Text("Threshold \(Int(threshold)) ppm")
            }
            .disabled(!canCommand)
            .accessibilityIdentifier("ctl.threshold")
            Button("Send threshold") { controller.setThreshold(UInt16(threshold)) }
                .accessibilityIdentifier("btn.sendThreshold")
                .disabled(!canCommand)
            Button("Fan on") { controller.setFan(true) }
                .accessibilityIdentifier("btn.fanOn")
                .disabled(!canCommand)
            Button("Silence alarm") { controller.silenceAlarm() }
                .disabled(!canCommand)
            if let busy = controller.commandInFlight {
                LabeledContent("Sending", value: busy)
            }
            if let o = controller.lastOutcome {
                LabeledContent("Last command") {
                    Text("\(o.name): \(o.text)")
                        .accessibilityIdentifier("cmd.outcome")
                }
            }
        }
    }

    private var statusSection: some View {
        Section("Device status") {
            if let s = controller.status {
                LabeledContent("Firmware", value: s.firmware)
                LabeledContent("Threshold") {
                    Text("\(s.thresholdPpm) ppm").accessibilityIdentifier("status.threshold")
                }
                LabeledContent("Fan", value: s.fanOn ? "on" : "off")
            } else {
                Text("No status").foregroundStyle(.secondary)
            }
        }
    }

    private var logText: String {
        switch controller.logState {
        case .idle: return "Idle"
        case .downloading: return "Downloading..."
        case .done(let n): return "Done (\(n) records)"
        case .failed(let reason): return "Failed: \(reason)"
        }
    }

    private var logSection: some View {
        Section("Event log") {
            Button("Download log") { controller.downloadLog() }
                .accessibilityIdentifier("btn.downloadLog")
                .disabled(controller.state != "READY")
            LabeledContent("Log") { Text(logText).accessibilityIdentifier("log.state") }
            ForEach(Array(controller.logRecords.enumerated()), id: \.offset) { _, e in
                HStack {
                    Text("\(e.uptimeS) s").monospacedDigit()
                    Spacer()
                    Text("\(e.from) → \(e.to)")
                    Text("\(e.ppm) ppm").foregroundStyle(.secondary).monospacedDigit()
                }
                .font(.footnote)
            }
        }
    }
}
