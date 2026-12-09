#pragma once

// NimBLE transport adapter (NimBLE-Arduino 2.x). BUILD-ONLY: never run on hardware.
// Same GATT service and routing as the macOS simulator (sim-macos): frames are routed by TYPE,
// STATUS is the value of the status characteristic and is refreshed on every read.
// Moves bytes only; all protocol logic lives in the core.

#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <cstddef>
#include <cstdint>

#include "bsn/device.hpp"
#include "bsn/transport.hpp"

class BleLink final : public bsn::Transport {
 public:
  void begin(unsigned long baud);
  void attach(bsn::DeviceNode& node) { node_ = &node; }
  /// Feeds the command bytes queued by the BLE callbacks to the node. Call from loop(), never from
  /// write() or a BLE callback.
  void poll();

  /// Guards the node: BLE callbacks run on the NimBLE host task, loop() on the Arduino task.
  void lock();
  void unlock();

  bool write(const std::uint8_t* data, std::size_t len) noexcept override;

  // Called by the NimBLE callbacks (host task).
  void on_connect(std::uint16_t att_mtu);
  void on_disconnect();
  void on_mtu(std::uint16_t att_mtu);
  void on_status_read();
  void on_command(const std::uint8_t* data, std::size_t len);

 private:
  static constexpr std::size_t kRxCapacity = 1024;

  /// Empties the command ring. Call with the node lock held.
  void clear_rx();

  bsn::DeviceNode* node_ = nullptr;
  volatile bool connected_ = false;
  SemaphoreHandle_t mutex_ = nullptr;
  StaticSemaphore_t mutex_storage_{};

  // Command bytes written by the central: byte ring filled by the host task, drained by loop().
  portMUX_TYPE rx_lock_ = portMUX_INITIALIZER_UNLOCKED;
  std::uint8_t rx_[kRxCapacity] = {};
  std::size_t rx_head_ = 0;
  std::size_t rx_size_ = 0;
};
