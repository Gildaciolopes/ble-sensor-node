import BSNKit
import SwiftUI

struct ContentView: View {
    @EnvironmentObject var c: PeripheralController

    var body: some View {
        ScrollView {
            VStack(spacing: 16) {
                HStack(alignment: .top, spacing: 16) {
                    StatusCard()
                    SensorCard()
                }
                HStack(alignment: .top, spacing: 16) {
                    FaultCard()
                    CountersCard()
                }
                FrameLogCard()
            }
            .padding(20)
        }
    }
}

// MARK: Building blocks

private struct Card<Content: View>: View {
    let title: String
    let systemImage: String
    @ViewBuilder var content: Content

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            Label(title, systemImage: systemImage).font(.headline)
            content
        }
        .padding(14)
        .frame(maxWidth: .infinity, alignment: .topLeading)
        .background(.quaternary.opacity(0.5), in: RoundedRectangle(cornerRadius: 12))
    }
}

private struct Row: View {
    let label: String
    let value: String
    var body: some View {
        HStack {
            Text(label).foregroundStyle(.secondary)
            Spacer()
            Text(value).monospacedDigit()
        }
    }
}

private struct Dot: View {
    let on: Bool
    var color: Color = .green
    var body: some View {
        Circle().fill(on ? color : Color.secondary.opacity(0.4)).frame(width: 10, height: 10)
    }
}

private func stateName(_ s: UInt8) -> String {
    switch s {
    case 0: return "IDLE"
    case 1: return "MONITORING"
    case 2: return "ALARM"
    case 3: return "VENTING"
    case 4: return "COOLDOWN"
    default: return "STATE \(s)"
    }
}

private func stateColor(_ s: UInt8) -> Color {
    switch s {
    case 1: return .green
    case 2: return .red
    case 3: return .orange
    default: return .gray
    }
}

// MARK: Cards

private struct StatusCard: View {
    @EnvironmentObject var c: PeripheralController
    var body: some View {
        Card(title: "Bluetooth", systemImage: "antenna.radiowaves.left.and.right") {
            Row(label: "Adapter", value: c.bluetoothDescription)
            HStack {
                Text("Advertising").foregroundStyle(.secondary)
                Spacer()
                Dot(on: c.isAdvertising)
                Text(c.isAdvertising ? "BSN-Sim" : "No")
            }
            HStack {
                Text("Central").foregroundStyle(.secondary)
                Spacer()
                Dot(on: c.isConnected, color: .blue)
                Text(c.isConnected ? "Connected" : "None")
            }
            Row(label: "ATT MTU", value: c.isConnected ? "\(c.attMTUValue)" : "-")
        }
    }
}

private struct SensorCard: View {
    @EnvironmentObject var c: PeripheralController
    var body: some View {
        let s = c.deviceState
        Card(title: "Sensor", systemImage: "aqi.medium") {
            HStack {
                Text("\(Int(c.ppm)) ppm").font(.system(size: 28, weight: .semibold, design: .rounded))
                    .monospacedDigit()
                Spacer()
                Text(stateName(s.state))
                    .font(.subheadline.bold())
                    .padding(.horizontal, 10).padding(.vertical, 4)
                    .background(stateColor(s.state).opacity(0.25), in: Capsule())
                    .foregroundStyle(stateColor(s.state))
            }
            Slider(value: $c.ppm, in: 0...1000, step: 5)
            HStack {
                Button("Normal 120") { c.ppm = 120 }
                Button("Leak 650") { c.ppm = 650 }
            }
            Divider()
            Row(label: "Threshold", value: "\(s.threshold) ppm")
            HStack {
                Text("Buzzer").foregroundStyle(.secondary); Dot(on: s.buzzerOn, color: .red)
                Spacer()
                Text("Fan").foregroundStyle(.secondary); Dot(on: s.fanOn, color: .blue)
            }
            Row(label: "Uptime", value: "\(s.uptimeSeconds) s")
            Row(label: "Log records", value: "\(s.logRecords)")
        }
    }
}

private struct FaultRow: View {
    let title: String
    @Binding var enabled: Bool
    @Binding var percent: Double
    let count: String

    var body: some View {
        VStack(alignment: .leading, spacing: 2) {
            HStack {
                Toggle(title, isOn: $enabled).toggleStyle(.switch)
                Spacer()
                Text("\(Int(percent))%").monospacedDigit().foregroundStyle(.secondary)
                Text(count).monospacedDigit().frame(minWidth: 70, alignment: .trailing)
            }
            Slider(value: $percent, in: 0...100, step: 1).disabled(!enabled)
        }
    }
}

private struct FaultCard: View {
    @EnvironmentObject var c: PeripheralController
    var body: some View {
        let f = c.faultStats
        Card(title: "Fault injection", systemImage: "bolt.horizontal") {
            Text("Counts shown as out / in").font(.caption).foregroundStyle(.secondary)
            FaultRow(
                title: "Drop", enabled: $c.dropEnabled, percent: $c.dropPercent,
                count: "\(f.outDropped) / \(f.inDropped)")
            FaultRow(
                title: "Corrupt", enabled: $c.corruptEnabled, percent: $c.corruptPercent,
                count: "\(f.outCorrupted) / \(f.inCorrupted)")
            FaultRow(
                title: "Duplicate", enabled: $c.duplicateEnabled, percent: $c.duplicatePercent,
                count: "\(f.outDuplicated) / \(f.inDuplicated)")
            HStack {
                Text("Seed").foregroundStyle(.secondary)
                TextField("1", text: $c.seedText).textFieldStyle(.roundedBorder).frame(width: 120)
                Text("changing a fault restarts the sequence and the counts")
                    .font(.caption).foregroundStyle(.secondary)
            }
        }
    }
}

private struct CountersCard: View {
    @EnvironmentObject var c: PeripheralController
    var body: some View {
        let s = c.deviceState
        Card(title: "Counters", systemImage: "number") {
            Row(label: "Reliable frames sent", value: "\(s.framesSent)")
            Row(label: "Retransmissions", value: "\(s.retransmissions)")
            Row(label: "Frames received", value: "\(s.framesReceived)")
            Row(label: "Rejected commands", value: "\(s.rejectedCommands)")
            Row(label: "Notify queue drops", value: "\(c.queueDrops)")
        }
    }
}

private struct FrameLogCard: View {
    @EnvironmentObject var c: PeripheralController
    private static let shown = 80

    var body: some View {
        let entries = Array(c.frameLog.suffix(Self.shown).reversed())
        let total = c.frameLog.count
        Card(title: "Frame log", systemImage: "list.bullet.rectangle") {
            HStack {
                Text("Newest first, last \(Self.shown)").font(.caption).foregroundStyle(.secondary)
                Spacer()
                Button("Clear") { c.clearLog() }
            }
            LazyVStack(alignment: .leading, spacing: 2) {
                ForEach(Array(entries.enumerated()), id: \.offset) { i, e in
                    HStack(alignment: .firstTextBaseline, spacing: 8) {
                        Text(String(format: "%8.3f", Double(e.timestampMs) / 1000))
                            .foregroundStyle(.secondary)
                        Text(e.direction == .incoming ? "IN  <-" : "OUT ->")
                            .foregroundStyle(e.direction == .incoming ? .blue : .green)
                        Text(e.line).textSelection(.enabled)
                    }
                    .font(.system(.caption, design: .monospaced))
                    .id(total - i)
                }
            }
            .frame(maxWidth: .infinity, minHeight: 160, alignment: .topLeading)
        }
    }
}
