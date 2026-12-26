#include "protocol.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstdio>

namespace {
constexpr uint32_t BASE_DELAY_MS = 1000;
constexpr uint32_t MAX_DELAY_MS = 60000;
constexpr unsigned MAX_DOUBLINGS = 6;  // 2^6 с уже більше за найбільшу затримку
constexpr float JITTER = 0.2F;

constexpr int HTTP_REQUEST_TIMEOUT = 408;
constexpr int HTTP_TOO_MANY_REQUESTS = 429;

/// Текст поля або порожній рядок, якщо поля немає чи воно null.
std::string textOf(JsonVariantConst value) { return value.is<const char*>() ? value.as<const char*>() : ""; }
}  // namespace

DeliveryStatus classifyResponse(int httpCode) {
  if (httpCode >= 200 && httpCode < 300) return DeliveryStatus::Delivered;
  const bool temporary = httpCode == HTTP_REQUEST_TIMEOUT || httpCode == HTTP_TOO_MANY_REQUESTS;
  // Решта кодів 4xx означає помилку в самому запиті; від'ємні коди HTTPClient – відсутність зв'язку
  return httpCode >= 400 && httpCode < 500 && !temporary ? DeliveryStatus::Refused : DeliveryStatus::Retry;
}

uint32_t retryDelayMs(unsigned attempt, float randomUnit) {
  const uint32_t delay = std::min(MAX_DELAY_MS, BASE_DELAY_MS << std::min(attempt, MAX_DOUBLINGS));
  const float factor = 1.0F + JITTER * (2.0F * randomUnit - 1.0F);
  return static_cast<uint32_t>(static_cast<float>(delay) * factor);
}

std::string makeIdempotencyKey(const std::string& deviceId, uint32_t bootId, uint32_t number) {
  char suffix[24];
  std::snprintf(suffix, sizeof(suffix), ":%08lx:%lu", static_cast<unsigned long>(bootId),
                static_cast<unsigned long>(number));
  return "dev:" + deviceId + suffix;
}

std::string buildEventBody(const StationEvent& event) {
  JsonDocument document;
  document["idempotencyKey"] = event.idempotencyKey;
  document["type"] = "DeviceActionDetected";
  document["payload"]["sequence"] = event.sequence;
  if (!event.occurredAt.empty()) document["occurredAt"] = event.occurredAt;
  std::string body;
  serializeJson(document, body);
  return body;
}

bool parseConfig(const std::string& json, StationConfig& config) {
  JsonDocument document;
  if (deserializeJson(document, json) || !document["deviceId"].is<const char*>()) return false;
  config.deviceId = textOf(document["deviceId"]);
  config.sessionStatus = textOf(document["sessionStatus"]);
  config.stationId = textOf(document["stationId"]);
  config.stationTitle = textOf(document["stationTitle"]);
  config.expectedSequence = textOf(document["deviceActionSequence"]);
  config.activeTeamId = textOf(document["activeTeamId"]);
  config.serverTimeUtc = textOf(document["serverTimeUtc"]);
  return true;
}

bool parseEventResult(const std::string& json, EventResult& result) {
  JsonDocument document;
  if (deserializeJson(document, json) || !document["event"]["result"].is<const char*>()) return false;
  const JsonObjectConst event = document["event"];
  result.accepted = textOf(event["result"]) == "Accepted";
  result.duplicate = document["duplicate"] | false;
  result.points = event["pointsDelta"] | 0;
  result.reason = textOf(event["reason"]);
  result.reasonText = textOf(event["reasonText"]);
  return true;
}

EventResult parseProblem(const std::string& json, int httpCode) {
  EventResult result;
  JsonDocument document;
  if (!deserializeJson(document, json)) {
    result.reason = textOf(document["code"]);
    result.reasonText = textOf(document["title"]);
  }
  if (result.reason.empty()) result.reason = "HTTP " + std::to_string(httpCode);
  return result;
}

std::size_t countActions(const std::string& sequence) {
  std::size_t count = 0;
  bool insideAction = false;
  for (const char symbol : sequence) {
    if (symbol == ',') {
      insideAction = false;
    } else if (symbol != ' ' && !insideAction) {
      insideAction = true;
      ++count;
    }
  }
  return count;
}
