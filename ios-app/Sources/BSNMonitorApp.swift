import BSNKit
import SwiftUI

@main
struct BSNMonitorApp: App {
    @StateObject private var controller = CentralController(
        central: CoreBluetoothCentral(), clock: AppClock.nowMs)

    var body: some Scene {
        WindowGroup {
            ContentView()
                .environmentObject(controller)
        }
    }
}

/// One monotonic millisecond clock for the whole app (timer, buttons and CoreBluetooth events),
/// truncated to UInt32: it wraps after ~49 days and the core compares times wrap-safe.
enum AppClock {
    private static let startNs = DispatchTime.now().uptimeNanoseconds

    static func nowMs() -> UInt32 {
        UInt32(truncatingIfNeeded: (DispatchTime.now().uptimeNanoseconds &- startNs) / 1_000_000)
    }
}
