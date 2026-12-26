#pragma once

#include <cstdint>

// Математична обробка сигналів датчиків. Модуль не залежить від Arduino,
// тому перевіряється автоматичними тестами на комп'ютері.

/// Прискорення за трьома осями в частках g.
struct Vector3 {
  float x = 0;
  float y = 0;
  float z = 0;

  float dot(const Vector3& other) const;
  float length() const;
};

/// Кут між двома векторами в градусах: θ = arccos(a·b / (|a|·|b|)).
float angleBetween(const Vector3& a, const Vector3& b);

/// Фільтр нижніх частот першого порядку: y += dt / (τ + dt) · (x − y).
class LowPassFilter {
 public:
  Vector3 update(const Vector3& sample, float periodMs, float timeConstantMs);
  void reset() { initialized_ = false; }

 private:
  Vector3 value_;
  bool initialized_ = false;
};

/// Приймає новий стан контакту лише після того, як він не змінювався заданий час.
class Debouncer {
 public:
  explicit Debouncer(bool initialState = false) : stable_(initialState), candidate_(initialState) {}

  /// Повертає true, якщо підтверджений стан змінився.
  bool update(bool raw, uint32_t nowMs, uint32_t holdMs);
  bool state() const { return stable_; }

 private:
  bool stable_;
  bool candidate_;
  uint32_t candidateSinceMs_ = 0;
};

/// Розпізнає нахил відносно опорного положення.
class TiltDetector {
 public:
  struct Parameters {
    float thresholdDegrees;
    uint32_t holdMs;
    float filterMs;
  };

  void setReference(const Vector3& gravity);
  Vector3 reference() const { return reference_; }

  /// Повертає true один раз, коли реквізит нахилено й утримано заданий час.
  bool update(const Vector3& sample, uint32_t nowMs, float periodMs, const Parameters& parameters);
  float angleDegrees() const { return angle_; }

 private:
  Vector3 reference_{0, 0, 1};
  LowPassFilter filter_;
  Debouncer tilted_;
  float angle_ = 0;
};

/// Визначає опорне положення як середнє N вимірів і перевіряє, що реквізит нерухомий.
class Calibrator {
 public:
  static constexpr uint16_t SAMPLES = 100;
  static constexpr float MAX_DEVIATION_G = 0.05F;

  enum class Status { Collecting, Ready, Unstable };

  Status add(const Vector3& sample);
  Vector3 mean() const { return mean_; }
  /// Середньоквадратичне відхилення вимірів, g.
  float deviation() const;

 private:
  uint16_t count_ = 0;
  Vector3 mean_;
  float squaredDistance_ = 0;
};
