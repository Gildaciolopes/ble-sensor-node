#include "uart_link.hpp"

#if !(defined(BSN_TRANSPORT_BLE) && BSN_TRANSPORT_BLE)

#include <Arduino.h>

void UartLink::begin(unsigned long baud) {
  Serial.setRxBufferSize(2048);  // a full hex line can arrive in one burst
  Serial.begin(baud);
}

// D4: DeviceNode / Endpoint / ReliableSender call Transport::write once per complete frame
// (encode_frame into a buffer, then one write), so one write is one frame and one hex line.
bool UartLink::write(const std::uint8_t* data, std::size_t len) noexcept {
#if BSN_UART_HEX
  bsnfw::format_hex_line(data, len, line_, sizeof line_);
  Serial.println(line_);
  return true;
#else
  return Serial.write(data, len) == len;
#endif
}

void UartLink::poll() {
  if (node_ == nullptr) return;
#if BSN_UART_HEX
  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c < 0) break;
    switch (reader_.feed(static_cast<char>(c))) {
      case bsnfw::HexEvent::Bytes:
        node_->on_bytes(reader_.bytes(), reader_.size());
        break;
      case bsnfw::HexEvent::Error:
        Serial.println(reader_.error() == bsnfw::HexError::TooLong ? "# bad hex: line too long"
                                                                   : "# bad hex: not whole hex bytes");
        break;
      case bsnfw::HexEvent::None:
        break;
    }
  }
#else
  std::uint8_t buf[64];
  // Read only what is already buffered: readBytes() would block for the serial timeout.
  for (int avail = Serial.available(); avail > 0; avail = Serial.available()) {
    const size_t want = static_cast<size_t>(avail) < sizeof buf ? static_cast<size_t>(avail) : sizeof buf;
    const size_t n = Serial.readBytes(buf, want);
    if (n == 0) break;
    node_->on_bytes(buf, n);
  }
#endif
}

#endif  // transport
