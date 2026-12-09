// ESP32 firmware: a thin shell around bsn::DeviceNode (../core).
// Arduino clock + ADC reading + GPIO outputs + one transport adapter chosen at build time:
//   BSN_TRANSPORT_UART (Wokwi, default)   BSN_TRANSPORT_BLE (NimBLE, build-only)
#include <Arduino.h>

#include <new>

#include "bsn/clock.hpp"
#include "bsn/device.hpp"
#include "bsn_fw.hpp"

#if defined(BSN_TRANSPORT_BLE) && BSN_TRANSPORT_BLE
#include "ble_link.hpp"
using Link = BleLink;
#else
#include "uart_link.hpp"
using Link = UartLink;
#endif

namespace {

constexpr int kGasSensorPin = 34;  // analog out of the MQ2 module
constexpr int kBuzzerPin = 25;
constexpr int kFanPin = 26;  // LED in the Wokwi diagram stands in for the fan
constexpr unsigned long kBaud = 115200;
constexpr std::uint32_t kSamplePeriodMs = 100;

class ArduinoClock final : public bsn::Clock {
 public:
  std::uint32_t now_ms() const noexcept override { return millis(); }
};

class LinkGuard {
 public:
  explicit LinkGuard(Link& link) : link_(link) { link_.lock(); }
  ~LinkGuard() { link_.unlock(); }
  LinkGuard(const LinkGuard&) = delete;
  LinkGuard& operator=(const LinkGuard&) = delete;

 private:
  Link& link_;
};

ArduinoClock clock_source;
Link g_link;
// The node reads the clock in its constructor, so it is built in setup() (after the Arduino runtime
// is up) into static storage: no heap.
alignas(bsn::DeviceNode) unsigned char node_storage[sizeof(bsn::DeviceNode)];
bsn::DeviceNode* node_ptr = nullptr;
std::uint32_t last_sample_ms = 0;

}  // namespace

void setup() {
  pinMode(kBuzzerPin, OUTPUT);
  pinMode(kFanPin, OUTPUT);
  node_ptr = new (node_storage) bsn::DeviceNode(g_link, clock_source);
  g_link.attach(*node_ptr);
  g_link.begin(kBaud);
}

void loop() {
  g_link.poll();
  bsn::DeviceNode& node = *node_ptr;

  {
    const LinkGuard guard(g_link);
    const std::uint32_t now = clock_source.now_ms();
    if (now - last_sample_ms >= kSamplePeriodMs) {
      last_sample_ms = now;
      node.set_reading(bsnfw::adc_to_ppm(analogRead(kGasSensorPin)));
    }
    node.poll();

    const bsnfw::Outputs out = bsnfw::mirror(node.sensor());
    digitalWrite(kBuzzerPin, out.buzzer ? HIGH : LOW);
    digitalWrite(kFanPin, out.fan ? HIGH : LOW);
  }

  delay(1);
}
