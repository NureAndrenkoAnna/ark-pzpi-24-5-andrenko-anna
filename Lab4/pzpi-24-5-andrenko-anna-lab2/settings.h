#pragma once

#include <string>

// Налаштування станції та перевірка їхніх значень. Модуль не залежить від Arduino.

struct Settings {
  std::string wifiSsid;
  std::string wifiPassword;
  std::string serverUrl;
  std::string deviceKey;
  std::string language = "uk";  // uk або en
  int tiltDegrees = 35;         // поріг нахилу
  int tiltHoldMs = 300;         // скільки утримувати нахил
  int debounceMs = 40;          // час заспокоєння контактів
  int filterMs = 100;           // стала часу фільтра акселерометра
  int sequenceTimeoutS = 15;    // найбільша пауза між діями
  int pollS = 3;                // період запиту налаштувань із сервера

  static Settings withDefaults();
  bool isUkrainian() const { return language == "uk"; }
};

/// Опис числового налаштування: назва та допустимі межі.
struct NumericSetting {
  const char* name;
  int Settings::* field;
  int minimum;
  int maximum;
};

/// Опис текстового налаштування; isValid перевіряє значення перед збереженням.
struct TextSetting {
  const char* name;
  std::string Settings::* field;
  bool (*isValid)(const std::string&);
  bool isSecret;
};

extern const NumericSetting NUMERIC_SETTINGS[6];
extern const TextSetting TEXT_SETTINGS[5];

enum class SetStatus { Changed, UnknownName, InvalidValue };

/// Змінює налаштування за назвою; неправильне значення не застосовується.
SetStatus applySetting(Settings& settings, const std::string& name, const std::string& value);

/// Приховує секретне значення, залишаючи кілька перших символів.
std::string maskSecret(const std::string& value);
