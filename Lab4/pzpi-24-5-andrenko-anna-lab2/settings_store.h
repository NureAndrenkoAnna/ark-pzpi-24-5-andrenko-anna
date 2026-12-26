#pragma once

#include <optional>

#include "settings.h"
#include "signal_processing.h"

/// Зберігає налаштування та опорне положення в енергонезалежній пам'яті (NVS).
/// Доступний з двох задач FreeRTOS, тому поточні значення захищено м'ютексом.
class SettingsStore {
 public:
  void begin();

  /// Копія поточних налаштувань.
  Settings current() const;
  void save(const Settings& settings);
  /// Повертає початкові налаштування та видаляє опорне положення.
  void reset();

  std::optional<Vector3> loadReference() const;
  void saveReference(const Vector3& reference);

 private:
  void replaceCurrent(const Settings& settings);

  void* mutex_ = nullptr;  // SemaphoreHandle_t
  Settings settings_;
};
