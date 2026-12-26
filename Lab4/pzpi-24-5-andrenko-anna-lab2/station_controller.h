#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "protocol.h"

/// Дія гравця з реквізитом.
enum class Action { Open, Press, Tilt };

const char* actionName(Action action);

enum class StationState {
  Offline,      // немає зв'язку із сервером
  NotReady,     // станцію не прив'язано або сесія не триває
  WaitingTeam,  // жодна команда не почала завдання
  Collecting,   // станція приймає дії команди
  Sending       // подія очікує на рішення сервера
};

/// Бізнес-логіка станції: визначає її стан і складає з дій гравця подію для сервера.
/// Правильність послідовності перевіряє лише сервер, тому він бачить і помилкові спроби.
class StationController {
 public:
  /// bootId відрізняє події цього запуску від подій попередніх запусків.
  explicit StationController(uint32_t bootId) : bootId_(bootId) {}

  StationState state() const;
  const StationConfig& config() const { return config_; }
  std::string collectedSequence() const;
  std::size_t expectedLength() const;

  void onConfig(const StationConfig& config);
  void onConnectionLost() { connected_ = false; }

  /// Враховує дію. Повертає false, якщо станція зараз не приймає дій.
  bool onAction(Action action, uint32_t nowMs);

  /// Скидає незавершену послідовність після паузи. Повертає true, якщо її скинуто.
  bool resetIfIdle(uint32_t nowMs, uint32_t timeoutMs);

  /// Повертає подію, коли виконано потрібну кількість дій; станція переходить до очікування відповіді.
  std::optional<StationEvent> takeEvent(const std::string& occurredAt);
  void onEventResult(const EventResult& result);

 private:
  uint32_t bootId_;
  uint32_t eventNumber_ = 0;
  uint32_t lastActionMs_ = 0;
  bool connected_ = false;
  bool sending_ = false;
  StationConfig config_;
  std::vector<Action> actions_;
};
