#include "settings.h"

#include <cstdlib>

#include "config.h"

namespace {
constexpr std::size_t MAX_SSID_LENGTH = 32;
constexpr std::size_t MIN_WIFI_PASSWORD_LENGTH = 8;
constexpr std::size_t MAX_WIFI_PASSWORD_LENGTH = 63;
constexpr std::size_t VISIBLE_SECRET_CHARS = 5;
constexpr char HTTPS_PREFIX[] = "https://";
constexpr std::size_t HTTPS_PREFIX_LENGTH = sizeof(HTTPS_PREFIX) - 1;
constexpr char DEVICE_KEY_PREFIX[] = "dk_";

bool isSsid(const std::string& value) { return !value.empty() && value.size() <= MAX_SSID_LENGTH; }

bool isWifiPassword(const std::string& value) {
  return value.empty() || (value.size() >= MIN_WIFI_PASSWORD_LENGTH && value.size() <= MAX_WIFI_PASSWORD_LENGTH);
}

// Ключ пристрою передається в кожному запиті, тому незахищений HTTP не дозволено
bool isServerUrl(const std::string& value) {
  return value.size() > HTTPS_PREFIX_LENGTH && value.compare(0, HTTPS_PREFIX_LENGTH, HTTPS_PREFIX) == 0 &&
         value.find(' ') == std::string::npos;
}

bool isDeviceKey(const std::string& value) {
  return value.rfind(DEVICE_KEY_PREFIX, 0) == 0 && value.find(' ') == std::string::npos;
}

bool isLanguage(const std::string& value) { return value == "uk" || value == "en"; }

bool parseInteger(const std::string& text, long& result) {
  char* end = nullptr;
  result = std::strtol(text.c_str(), &end, 10);
  return !text.empty() && *end == '\0';
}
}  // namespace

const NumericSetting NUMERIC_SETTINGS[6] = {
    {"tilt", &Settings::tiltDegrees, 15, 80},       {"hold", &Settings::tiltHoldMs, 50, 3000},
    {"debounce", &Settings::debounceMs, 5, 500},    {"filter", &Settings::filterMs, 0, 2000},
    {"timeout", &Settings::sequenceTimeoutS, 3, 120}, {"poll", &Settings::pollS, 1, 60},
};

const TextSetting TEXT_SETTINGS[5] = {
    {"ssid", &Settings::wifiSsid, isSsid, false},
    {"password", &Settings::wifiPassword, isWifiPassword, true},
    {"server", &Settings::serverUrl, isServerUrl, false},
    {"key", &Settings::deviceKey, isDeviceKey, true},
    {"lang", &Settings::language, isLanguage, false},
};

Settings Settings::withDefaults() {
  Settings settings;
  settings.wifiSsid = defaults::WIFI_SSID;
  settings.wifiPassword = defaults::WIFI_PASSWORD;
  settings.serverUrl = defaults::SERVER_URL;
  settings.deviceKey = defaults::DEVICE_KEY;
  return settings;
}

SetStatus applySetting(Settings& settings, const std::string& name, const std::string& value) {
  for (const auto& item : NUMERIC_SETTINGS) {
    if (name != item.name) continue;
    long number = 0;
    if (!parseInteger(value, number) || number < item.minimum || number > item.maximum) return SetStatus::InvalidValue;
    settings.*item.field = static_cast<int>(number);
    return SetStatus::Changed;
  }
  for (const auto& item : TEXT_SETTINGS) {
    if (name != item.name) continue;
    if (!item.isValid(value)) return SetStatus::InvalidValue;
    settings.*item.field = value;
    return SetStatus::Changed;
  }
  return SetStatus::UnknownName;
}

std::string maskSecret(const std::string& value) {
  if (value.empty()) return "-";
  return value.size() <= VISIBLE_SECRET_CHARS * 2 ? "***" : value.substr(0, VISIBLE_SECRET_CHARS) + "***";
}
