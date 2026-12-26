#include "settings_store.h"

#include <Arduino.h>
#include <Preferences.h>

namespace {
constexpr char SETTINGS_SPACE[] = "settings";
constexpr char CALIBRATION_SPACE[] = "calibration";
constexpr char REFERENCE_KEY[] = "reference";

/// Звільняє м'ютекс автоматично під час виходу з блоку.
class Lock {
 public:
  explicit Lock(void* mutex) : mutex_(static_cast<SemaphoreHandle_t>(mutex)) { xSemaphoreTake(mutex_, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mutex_); }
  Lock(const Lock&) = delete;
  Lock& operator=(const Lock&) = delete;

 private:
  SemaphoreHandle_t mutex_;
};
}  // namespace

void SettingsStore::begin() {
  mutex_ = xSemaphoreCreateMutex();
  Settings settings = Settings::withDefaults();
  Preferences memory;
  // За першого запуску простору імен ще немає: залишаються початкові значення
  if (memory.begin(SETTINGS_SPACE, true)) {
    for (const auto& item : NUMERIC_SETTINGS) {
      if (memory.isKey(item.name)) applySetting(settings, item.name, std::to_string(memory.getInt(item.name)));
    }
    for (const auto& item : TEXT_SETTINGS) {
      if (memory.isKey(item.name)) applySetting(settings, item.name, memory.getString(item.name).c_str());
    }
    memory.end();
  }
  replaceCurrent(settings);
}

Settings SettingsStore::current() const {
  const Lock lock(mutex_);
  return settings_;
}

void SettingsStore::save(const Settings& settings) {
  Preferences memory;
  memory.begin(SETTINGS_SPACE, false);
  for (const auto& item : NUMERIC_SETTINGS) memory.putInt(item.name, settings.*item.field);
  for (const auto& item : TEXT_SETTINGS) memory.putString(item.name, (settings.*item.field).c_str());
  memory.end();
  replaceCurrent(settings);
}

void SettingsStore::reset() {
  for (const char* space : {SETTINGS_SPACE, CALIBRATION_SPACE}) {
    Preferences memory;
    memory.begin(space, false);
    memory.clear();
    memory.end();
  }
  replaceCurrent(Settings::withDefaults());
}

std::optional<Vector3> SettingsStore::loadReference() const {
  Preferences memory;
  if (!memory.begin(CALIBRATION_SPACE, true)) return std::nullopt;
  Vector3 reference;
  const bool found = memory.getBytes(REFERENCE_KEY, &reference, sizeof(reference)) == sizeof(reference);
  memory.end();
  return found ? std::optional<Vector3>(reference) : std::nullopt;
}

void SettingsStore::saveReference(const Vector3& reference) {
  Preferences memory;
  memory.begin(CALIBRATION_SPACE, false);
  memory.putBytes(REFERENCE_KEY, &reference, sizeof(reference));
  memory.end();
}

void SettingsStore::replaceCurrent(const Settings& settings) {
  const Lock lock(mutex_);
  settings_ = settings;
}
