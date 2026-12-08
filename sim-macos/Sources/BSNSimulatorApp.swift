import SwiftUI

@main
struct BSNSimulatorApp: App {
    @StateObject private var controller = PeripheralController()

    var body: some Scene {
        WindowGroup("BSN Simulator") {
            ContentView()
                .environmentObject(controller)
                .frame(minWidth: 760, minHeight: 640)
        }
    }
}
