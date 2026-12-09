#include "ble_link.hpp"

#if defined(BSN_TRANSPORT_BLE) && BSN_TRANSPORT_BLE

#include <NimBLEDevice.h>

#include "bsn_fw.hpp"

namespace {

// GATT layout: docs/protocol.md "BLE mapping".
constexpr const char* kServiceUuid = "24AC5FA0-0C71-4872-A05F-17D09B4B597A";
constexpr const char* kTelemetryUuid = "F85F4E06-F919-4E55-8378-BC555C002308";
constexpr const char* kCommandUuid = "E2B3AA66-0E49-42C7-9865-412059F341AE";
constexpr const char* kResponseUuid = "AAF9A53A-F5B1-4A7F-BDA7-2952E5E01DF4";
constexpr const char* kStatusUuid = "FFC04E30-313C-4784-A123-0F1D9C7D01EA";
constexpr const char* kLocalName = "BSN-ESP32";
constexpr std::uint16_t kMinAttMtu = 23;

BleLink* g_link = nullptr;
NimBLECharacteristic* g_telemetry = nullptr;
NimBLECharacteristic* g_response = nullptr;
NimBLECharacteristic* g_status = nullptr;

class ServerCallbacks final : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer*, NimBLEConnInfo& info) override { g_link->on_connect(info.getMTU()); }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override { g_link->on_disconnect(); }
  void onMTUChange(uint16_t mtu, NimBLEConnInfo&) override { g_link->on_mtu(mtu); }
};

class StatusCallbacks final : public NimBLECharacteristicCallbacks {
  void onRead(NimBLECharacteristic*, NimBLEConnInfo&) override { g_link->on_status_read(); }
};

class CommandCallbacks final : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    const NimBLEAttValue value = c->getValue();
    g_link->on_command(value.data(), value.size());
  }
};

ServerCallbacks server_callbacks;
StatusCallbacks status_callbacks;
CommandCallbacks command_callbacks;

void start_advertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->start();
}

}  // namespace

void BleLink::begin(unsigned long /*baud*/) {
  g_link = this;
  mutex_ = xSemaphoreCreateMutexStatic(&mutex_storage_);

  NimBLEDevice::init(kLocalName);
  NimBLEServer* server = NimBLEDevice::createServer();
  server->setCallbacks(&server_callbacks);

  NimBLEService* service = server->createService(kServiceUuid);
  g_telemetry = service->createCharacteristic(kTelemetryUuid, NIMBLE_PROPERTY::NOTIFY);
  NimBLECharacteristic* command =
      service->createCharacteristic(kCommandUuid, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
  g_response = service->createCharacteristic(kResponseUuid, NIMBLE_PROPERTY::NOTIFY);
  g_status = service->createCharacteristic(kStatusUuid, NIMBLE_PROPERTY::READ);
  command->setCallbacks(&command_callbacks);
  g_status->setCallbacks(&status_callbacks);
  service->start();

  // Advertising data: flags + the 128-bit service UUID; the local name goes in the scan response
  // (both together would not fit in 31 bytes).
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  NimBLEAdvertisementData adv_data;
  adv_data.setFlags(BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP);
  adv_data.addServiceUUID(NimBLEUUID(kServiceUuid));
  adv->setAdvertisementData(adv_data);
  NimBLEAdvertisementData scan_data;
  scan_data.setName(kLocalName);
  adv->setScanResponseData(scan_data);
  start_advertising();
}

void BleLink::lock() {
  if (mutex_ != nullptr) xSemaphoreTake(mutex_, portMAX_DELAY);
}

void BleLink::unlock() {
  if (mutex_ != nullptr) xSemaphoreGive(mutex_);
}

bool BleLink::write(const std::uint8_t* data, std::size_t len) noexcept {
  switch (bsnfw::route_frame(data, len)) {
    case bsnfw::Route::Status:
      g_status->setValue(data, len);  // served on read; no notification
      return true;
    case bsnfw::Route::Telemetry:
      return connected_ && g_telemetry->notify(data, len);
    case bsnfw::Route::Response:
      return connected_ && g_response->notify(data, len);
    case bsnfw::Route::None:
      return false;
  }
  return false;
}

void BleLink::poll() {
  if (node_ == nullptr) return;
  std::uint8_t chunk[128];
  // Drain and feed under the node lock, so a connect/disconnect (which clears the ring under the
  // same lock) cannot slip in between and let an old connection's bytes reach a new session.
  lock();
  for (;;) {
    std::size_t n = 0;
    portENTER_CRITICAL(&rx_lock_);
    while (n < sizeof chunk && rx_size_ > 0) {
      chunk[n++] = rx_[rx_head_];
      rx_head_ = (rx_head_ + 1) % kRxCapacity;
      --rx_size_;
    }
    portEXIT_CRITICAL(&rx_lock_);
    if (n == 0) break;
    node_->on_bytes(chunk, n);
  }
  unlock();
}

void BleLink::clear_rx() {
  portENTER_CRITICAL(&rx_lock_);
  rx_head_ = 0;
  rx_size_ = 0;
  portEXIT_CRITICAL(&rx_lock_);
}

void BleLink::on_connect(std::uint16_t att_mtu) {
  if (node_ == nullptr) return;
  lock();
  node_->on_disconnect();  // a new connection replaces any previous session
  node_->set_att_mtu(att_mtu < kMinAttMtu ? kMinAttMtu : att_mtu);
  connected_ = true;
  clear_rx();
  unlock();
}

void BleLink::on_disconnect() {
  if (node_ != nullptr) {
    lock();
    connected_ = false;
    node_->on_disconnect();
    clear_rx();  // bytes from the connection that just ended must not be applied later
    unlock();
  }
  start_advertising();
}

void BleLink::on_mtu(std::uint16_t att_mtu) {
  if (node_ == nullptr) return;
  lock();
  node_->set_att_mtu(att_mtu < kMinAttMtu ? kMinAttMtu : att_mtu);
  unlock();
}

void BleLink::on_status_read() {
  if (node_ == nullptr) return;
  lock();
  node_->send_status();  // write() stores the fresh STATUS frame as the characteristic value
  unlock();
}

void BleLink::on_command(const std::uint8_t* data, std::size_t len) {
  portENTER_CRITICAL(&rx_lock_);
  for (std::size_t i = 0; i < len && rx_size_ < kRxCapacity; ++i) {
    rx_[(rx_head_ + rx_size_) % kRxCapacity] = data[i];
    ++rx_size_;
  }
  portEXIT_CRITICAL(&rx_lock_);
}

#endif  // transport
