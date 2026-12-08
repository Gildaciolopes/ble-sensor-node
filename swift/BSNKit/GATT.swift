/// GATT layout from docs/protocol.md ("BLE mapping"), as plain strings so BSNKit does not
/// import CoreBluetooth. The app converts these to `CBUUID`.
public enum GATT {
    public static let localName = "BSN-Sim"
    public static let service = "24AC5FA0-0C71-4872-A05F-17D09B4B597A"
    public static let telemetry = "F85F4E06-F919-4E55-8378-BC555C002308"
    public static let command = "E2B3AA66-0E49-42C7-9865-412059F341AE"
    public static let response = "AAF9A53A-F5B1-4A7F-BDA7-2952E5E01DF4"
    public static let status = "FFC04E30-313C-4784-A123-0F1D9C7D01EA"
}
