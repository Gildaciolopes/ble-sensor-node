#pragma once

// UART transport adapter. Two modes, chosen at build time:
//   BSN_UART_HEX=1  one text line per frame ("> HEX  # decoded"); accepts hex lines as input
//   BSN_UART_HEX=0  raw binary frames on the serial port
// Moves bytes only; all protocol logic lives in the core.

#include <cstddef>
#include <cstdint>

#include "bsn/device.hpp"
#include "bsn/transport.hpp"
#include "bsn_fw.hpp"

#ifndef BSN_UART_HEX
#define BSN_UART_HEX 1
#endif

class UartLink final : public bsn::Transport {
 public:
  void begin(unsigned long baud);
  void attach(bsn::DeviceNode& node) { node_ = &node; }
  /// Reads pending serial input and hands it to the node. Call from loop(), never from write().
  void poll();

  // Single-threaded: nothing to protect. (The BLE link needs these.)
  void lock() {}
  void unlock() {}

  bool write(const std::uint8_t* data, std::size_t len) noexcept override;

 private:
  bsn::DeviceNode* node_ = nullptr;
#if BSN_UART_HEX
  bsnfw::HexLineReader reader_;
  char line_[bsnfw::kMaxHexOut] = {};
#endif
};
