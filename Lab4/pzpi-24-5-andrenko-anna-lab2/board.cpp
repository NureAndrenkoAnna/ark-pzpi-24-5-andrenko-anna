#include "board.h"

#include <Arduino.h>
#include <Wire.h>

#include "config.h"

namespace {
constexpr uint8_t MPU_ADDRESS = 0x68;
constexpr uint8_t MPU_POWER_REGISTER = 0x6B;
constexpr uint8_t MPU_ACCELERATION_REGISTER = 0x3B;
constexpr uint8_t MPU_ACCELERATION_BYTES = 6;
constexpr float MPU_UNITS_PER_G = 16384.0F;  // діапазон ±2 g
constexpr uint32_t I2C_FREQUENCY_HZ = 400000;

constexpr uint32_t RESULT_MS = 3000;
constexpr uint32_t SLOW_BLINK_MS = 500;
constexpr uint32_t FAST_BLINK_MS = 120;

constexpr unsigned ACTION_TONE_HZ = 1500;
constexpr unsigned long ACTION_TONE_MS = 60;
constexpr unsigned SUCCESS_TONES_HZ[] = {784, 988, 1319};
constexpr unsigned long SUCCESS_TONE_MS = 130;
constexpr unsigned FAILURE_TONE_HZ = 220;
constexpr unsigned long FAILURE_TONE_MS = 600;

float readAxis() {
  const int high = Wire.read();
  const int low = Wire.read();
  return static_cast<int16_t>((high << 8) | low) / MPU_UNITS_PER_G;
}
}  // namespace

bool Sensors::begin() {
  pinMode(pins::REED_SWITCH, INPUT_PULLUP);
  pinMode(pins::BUTTON, INPUT_PULLUP);
  Wire.begin(pins::I2C_SDA, pins::I2C_SCL, I2C_FREQUENCY_HZ);
  // Після ввімкнення датчик перебуває в режимі сну
  Wire.beginTransmission(MPU_ADDRESS);
  Wire.write(MPU_POWER_REGISTER);
  Wire.write(0);
  return Wire.endTransmission() == 0;
}

bool Sensors::isBoxOpen() const { return digitalRead(pins::REED_SWITCH) == HIGH; }

bool Sensors::isButtonPressed() const { return digitalRead(pins::BUTTON) == LOW; }

std::optional<Vector3> Sensors::readAcceleration() const {
  Wire.beginTransmission(MPU_ADDRESS);
  Wire.write(MPU_ACCELERATION_REGISTER);
  if (Wire.endTransmission(false) != 0) return std::nullopt;
  if (Wire.requestFrom(MPU_ADDRESS, MPU_ACCELERATION_BYTES) != MPU_ACCELERATION_BYTES) return std::nullopt;
  Vector3 acceleration;
  acceleration.x = readAxis();
  acceleration.y = readAxis();
  acceleration.z = readAxis();
  return acceleration;
}

void Indicator::begin() {
  for (const uint8_t pin : {pins::LED_RED, pins::LED_GREEN, pins::LED_BLUE}) pinMode(pin, OUTPUT);
}

void Indicator::update(StationState state, uint32_t nowMs) {
  if (showingResult_ && nowMs - resultSinceMs_ < RESULT_MS) {
    show({!resultSuccess_, resultSuccess_, false});
    return;
  }
  showingResult_ = false;

  const bool slow = nowMs / SLOW_BLINK_MS % 2 == 0;
  const bool fast = nowMs / FAST_BLINK_MS % 2 == 0;
  switch (state) {
    case StationState::Offline:
      return show({slow, false, false});  // блимає червоним
    case StationState::NotReady:
      return show({false, false, slow});  // блимає синім
    case StationState::WaitingTeam:
      return show({false, false, true});  // синій
    case StationState::Collecting:
      return show({true, true, false});  // жовтий
    case StationState::Sending:
      return show({fast, fast, false});  // швидко блимає жовтим
  }
}

void Indicator::signalAction() { tone(pins::BUZZER, ACTION_TONE_HZ, ACTION_TONE_MS); }

void Indicator::signalResult(bool success, uint32_t nowMs) {
  showingResult_ = true;
  resultSuccess_ = success;
  resultSinceMs_ = nowMs;
  if (!success) {
    tone(pins::BUZZER, FAILURE_TONE_HZ, FAILURE_TONE_MS);
    return;
  }
  // У середовищі ESP32 сигнали з тривалістю стають у чергу й не зупиняють програму
  for (const unsigned frequency : SUCCESS_TONES_HZ) tone(pins::BUZZER, frequency, SUCCESS_TONE_MS);
}

void Indicator::show(Color color) {
  digitalWrite(pins::LED_RED, color.red);
  digitalWrite(pins::LED_GREEN, color.green);
  digitalWrite(pins::LED_BLUE, color.blue);
}
