#pragma once

#include <cstdint>
#include <optional>

#include "signal_processing.h"
#include "station_controller.h"

/// Датчики станції: геркон, кнопка та акселерометр MPU-6050.
class Sensors {
 public:
  /// Повертає false, якщо акселерометр не відповідає.
  bool begin();
  bool isBoxOpen() const;
  bool isButtonPressed() const;
  /// Прискорення в частках g або nullopt, якщо обмін шиною I2C не вдався.
  std::optional<Vector3> readAcceleration() const;
};

/// Показує стан станції трикольоровим світлодіодом і зумером без затримки основного циклу.
class Indicator {
 public:
  void begin();
  void update(StationState state, uint32_t nowMs);
  void signalAction();
  void signalResult(bool success, uint32_t nowMs);

 private:
  struct Color {
    bool red;
    bool green;
    bool blue;
  };

  static void show(Color color);

  bool showingResult_ = false;
  bool resultSuccess_ = false;
  uint32_t resultSinceMs_ = 0;
};
