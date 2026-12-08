// Firmware skeleton: reads the gas sensor and drives the buzzer and fan.
// The protocol core (../core) and the NimBLE / UART adapters are added in later specs.
#include <Arduino.h>

namespace {

constexpr int kGasSensorPin = 34;  // analog out of the MQ2 module
constexpr int kBuzzerPin = 25;
constexpr int kFanPin = 26;  // LED in the Wokwi diagram stands in for the fan
constexpr int kAlarmThresholdRaw = 2000;
constexpr unsigned long kSamplePeriodMs = 500;

unsigned long lastSampleMs = 0;

}  // namespace

void setup() {
  Serial.begin(115200);
  pinMode(kBuzzerPin, OUTPUT);
  pinMode(kFanPin, OUTPUT);
  Serial.println("ble-sensor-node firmware skeleton");
}

void loop() {
  const unsigned long now = millis();
  if (now - lastSampleMs < kSamplePeriodMs) {
    return;
  }
  lastSampleMs = now;

  const int raw = analogRead(kGasSensorPin);
  const bool alarm = raw >= kAlarmThresholdRaw;
  digitalWrite(kBuzzerPin, alarm ? HIGH : LOW);
  digitalWrite(kFanPin, alarm ? HIGH : LOW);

  Serial.printf("gas_raw=%d alarm=%d\n", raw, alarm ? 1 : 0);
}
