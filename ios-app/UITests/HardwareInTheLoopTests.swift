import XCTest

/// Hardware-in-the-loop tests: the app on a physical iPhone talks over real BLE to the macOS
/// simulator (sim-macos) running on the Mac next to it. Run them with `scripts/hil-ios.sh`, which
/// also quits and relaunches the Mac app when the reconnect test asks for it (lines starting
/// with `BSN-HIL`). They cannot run on the iOS Simulator (no Bluetooth) and are not part of CI.
final class HardwareInTheLoopTests: XCTestCase {
    private var app: XCUIApplication!

    override func setUp() {
        continueAfterFailure = false
        app = XCUIApplication()
        // The first launch asks for Bluetooth permission (English or Portuguese system UI).
        addUIInterruptionMonitor(withDescription: "Bluetooth permission") { alert in
            for title in ["Allow", "Permitir", "OK"] where alert.buttons[title].exists {
                alert.buttons[title].tap()
                return true
            }
            return false
        }
        app.launch()
    }

    override func tearDown() {
        let disconnect = app.buttons["btn.disconnect"]
        if disconnect.exists { disconnect.tap() }
    }

    // MARK: Tests

    func testConnectSendCommandAndDownloadLog() {
        connectToReady()
        XCTAssertTrue(app.staticTexts["reading.ppm"].waitForExistence(timeout: 5), "no telemetry")
        let ppm = app.staticTexts["reading.ppm"].label
        mark("telemetry ppm=\(ppm) state=\(app.staticTexts["reading.state"].label)")

        // Change the threshold to a value different from the current one.
        reveal(app.staticTexts["status.threshold"])
        XCTAssertTrue(app.staticTexts["status.threshold"].waitForExistence(timeout: 5), "no status")
        let before = value(app.staticTexts["status.threshold"])
        let taps = before == "400 ppm" ? 11 : 10  // stepper starts at 300, step 10
        let expected = "\(300 + taps * 10) ppm"
        reveal(app.buttons["btn.sendThreshold"])
        let increment = app.steppers["ctl.threshold"].buttons.element(boundBy: 1)
        for _ in 0..<taps { increment.tap() }
        app.buttons["btn.sendThreshold"].tap()
        waitFor(app.staticTexts["cmd.outcome"], labelContains: "applied", timeout: 10)
        reveal(app.staticTexts["status.threshold"])
        waitFor(app.staticTexts["status.threshold"], labelIs: expected, timeout: 10)
        mark("threshold \(before) -> \(expected) applied")

        // MONITORING (no leak on the Mac): the device refuses Fan on, and the ACK says so.
        reveal(app.buttons["btn.fanOn"])
        app.buttons["btn.fanOn"].tap()
        waitFor(app.staticTexts["cmd.outcome"], labelContains: "rejected: not allowed in this state", timeout: 10)
        mark("fan on refused: \(value(app.staticTexts["cmd.outcome"]))")

        reveal(app.buttons["btn.downloadLog"])
        app.buttons["btn.downloadLog"].tap()
        waitFor(app.staticTexts["log.state"], labelContains: "Done", timeout: 15)
        app.swipeUp()  // show the downloaded records in the screenshot
        mark("log \(value(app.staticTexts["log.state"]))")
    }

    func testReconnectsAfterDeviceRestart() {
        connectToReady()
        mark("QUIT_MAC_APP")  // the script quits sim-macos now
        waitFor(app.staticTexts["conn.state"], labelIs: "RECONNECT_WAIT", timeout: 60)
        mark("link lost, attempt=\(value(app.staticTexts["conn.attempt"]))")
        // Let at least one more backoff cycle run before the device comes back.
        waitFor(app.staticTexts["conn.attempt"], labelIs: "2", timeout: 40)
        mark("RELAUNCH_MAC_APP")  // the script relaunches sim-macos now
        waitFor(app.staticTexts["conn.state"], labelIs: "READY", timeout: 90)
        XCTAssertEqual(value(app.staticTexts["conn.attempt"]), "0", "backoff not reset")
        XCTAssertTrue(app.staticTexts["reading.ppm"].waitForExistence(timeout: 5), "no telemetry")
        mark("reconnected, attempt=0")
    }

    // MARK: Helpers

    private func connectToReady() {
        let connect = app.buttons["btn.connect"]
        XCTAssertTrue(connect.waitForExistence(timeout: 10))
        app.tap()  // lets the interruption monitor handle a pending permission alert
        waitForEnabled(connect, timeout: 15)
        mark("IDLE, Bluetooth on")
        // A system banner can cover the top row for a moment after launch: retry, then tap the
        // element's coordinate.
        for _ in 0..<5 where !connect.isHittable { sleep(1) }
        if connect.isHittable {
            connect.tap()
        } else {
            connect.coordinate(withNormalizedOffset: CGVector(dx: 0.5, dy: 0.5)).tap()
        }
        waitFor(app.staticTexts["conn.state"], labelIs: "READY", timeout: 20)
        mark("READY")
    }

    /// Printed to the xcodebuild log, where `scripts/hil-ios.sh` watches for it. Each mark also
    /// keeps a screenshot in the result bundle (`build/hil-ios.xcresult`), used for the README GIF.
    private func mark(_ text: String) {
        XCTContext.runActivity(named: "BSN-HIL \(text)") { activity in
            let shot = XCTAttachment(screenshot: XCUIScreen.main.screenshot())
            shot.name = "BSN-HIL \(text)"
            shot.lifetime = .keepAlways
            activity.add(shot)
        }
        print("BSN-HIL \(text)")
    }

    /// SwiftUI merges a `LabeledContent` row into one element labelled "Title, value".
    private func value(_ element: XCUIElement) -> String {
        let label = element.label
        guard let range = label.range(of: ", ", options: .backwards) else { return label }
        return String(label[range.upperBound...])
    }

    private func waitFor(_ element: XCUIElement, labelIs value: String, timeout: TimeInterval) {
        let predicate = NSPredicate(format: "label == %@ OR label ENDSWITH %@", value, ", \(value)")
        wait(element, predicate, timeout, "\(value)")
    }

    private func waitFor(_ element: XCUIElement, labelContains value: String, timeout: TimeInterval) {
        wait(element, NSPredicate(format: "label CONTAINS %@", value), timeout, "…\(value)…")
    }

    private func waitForEnabled(_ element: XCUIElement, timeout: TimeInterval) {
        wait(element, NSPredicate(format: "isEnabled == true"), timeout, "enabled")
    }

    private func wait(_ element: XCUIElement, _ predicate: NSPredicate, _ timeout: TimeInterval, _ what: String) {
        let exp = XCTNSPredicateExpectation(predicate: predicate, object: element)
        let result = XCTWaiter().wait(for: [exp], timeout: timeout)
        let current = element.exists ? element.label : "<missing>"
        XCTAssertEqual(result, .completed, "\(element.identifier): expected \(what), got \(current)")
    }

    /// The form is a lazy list: rows below the fold do not exist until scrolled to.
    private func reveal(_ element: XCUIElement) {
        var tries = 0
        while !(element.exists && element.isHittable) && tries < 8 {
            app.swipeUp()
            tries += 1
        }
    }
}
