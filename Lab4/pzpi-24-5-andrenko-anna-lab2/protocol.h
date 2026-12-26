#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// Обмін із сервером: формат запитів і відповідей, правила повторного надсилання.
// Модуль не залежить від Arduino.

/// Налаштування, які станція отримує з GET /api/devices/me/config.
struct StationConfig {
  std::string deviceId;
  std::string sessionStatus;
  std::string stationId;
  std::string stationTitle;
  std::string expectedSequence;
  std::string activeTeamId;
  std::string serverTimeUtc;
};

/// Подія, яку станція надсилає в POST /api/events.
struct StationEvent {
  std::string idempotencyKey;
  std::string sequence;
  std::string occurredAt;  // порожньо, якщо час ще не синхронізовано
};

/// Рішення сервера щодо події.
struct EventResult {
  bool accepted = false;
  bool duplicate = false;
  int points = 0;
  std::string reason;      // сталий код, наприклад WrongSequence
  std::string reasonText;  // пояснення мовою станції
};

enum class DeliveryStatus {
  Delivered,  // сервер обробив подію
  Retry,      // немає зв'язку або тимчасова помилка: подію треба надіслати ще раз
  Refused     // сервер відмовив остаточно, повторення не допоможе
};

DeliveryStatus classifyResponse(int httpCode);

/// Затримка перед повторною спробою: min(60 с, 1 с · 2^n) ± 20 %.
/// randomUnit – випадкове число від 0 до 1; воно розводить у часі запити кількох станцій.
uint32_t retryDelayMs(unsigned attempt, float randomUnit);

/// Ключ події dev:{пристрій}:{запуск}:{номер}: повторно надіслана подія не зараховується двічі.
std::string makeIdempotencyKey(const std::string& deviceId, uint32_t bootId, uint32_t number);

std::string buildEventBody(const StationEvent& event);
bool parseConfig(const std::string& json, StationConfig& config);
bool parseEventResult(const std::string& json, EventResult& result);
/// Опис помилки у форматі ProblemDetails.
EventResult parseProblem(const std::string& json, int httpCode);

/// Кількість дій у послідовності, розділеній комами.
std::size_t countActions(const std::string& sequence);
