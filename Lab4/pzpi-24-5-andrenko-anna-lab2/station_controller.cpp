#include "station_controller.h"

#include <algorithm>

namespace {
constexpr char SESSION_RUNNING[] = "Running";
constexpr char REASON_WRONG_SEQUENCE[] = "WrongSequence";

/// Хеш FNV-1a.
uint32_t hashOf(const std::string& text) {
  uint32_t hash = 2166136261U;
  for (const char symbol : text) hash = (hash ^ static_cast<uint8_t>(symbol)) * 16777619U;
  return hash;
}
}  // namespace

const char* actionName(Action action) {
  switch (action) {
    case Action::Open:
      return "open";
    case Action::Press:
      return "press";
    case Action::Tilt:
      return "tilt";
  }
  return "";
}

StationState StationController::state() const {
  if (sending_) return StationState::Sending;
  const bool ready = !config_.stationId.empty() && config_.sessionStatus == SESSION_RUNNING;
  // Команда, яка вже почала завдання, може завершити дії й під час короткого обриву зв'язку
  if (ready && !config_.activeTeamId.empty()) return StationState::Collecting;
  if (!connected_) return StationState::Offline;
  return ready ? StationState::WaitingTeam : StationState::NotReady;
}

std::string StationController::collectedSequence() const {
  std::string sequence;
  for (const Action action : actions_) {
    if (!sequence.empty()) sequence += ',';
    sequence += actionName(action);
  }
  return sequence;
}

std::size_t StationController::expectedLength() const {
  // Якщо послідовність не задано, станцію активує будь-яка одна дія
  return std::max<std::size_t>(1, countActions(config_.expectedSequence));
}

void StationController::onConfig(const StationConfig& config) {
  const bool taskChanged = config.activeTeamId != config_.activeTeamId || config.stationId != config_.stationId ||
                           config.expectedSequence != config_.expectedSequence;
  if (taskChanged) actions_.clear();
  // Час сервера робить номер запуску унікальним, навіть якщо генератор випадкових чисел повторився
  if (config_.deviceId.empty()) bootId_ ^= hashOf(config.serverTimeUtc);
  config_ = config;
  connected_ = true;
}

bool StationController::onAction(Action action, uint32_t nowMs) {
  if (state() != StationState::Collecting || actions_.size() >= expectedLength()) return false;
  actions_.push_back(action);
  lastActionMs_ = nowMs;
  return true;
}

bool StationController::resetIfIdle(uint32_t nowMs, uint32_t timeoutMs) {
  if (sending_ || actions_.empty() || nowMs - lastActionMs_ < timeoutMs) return false;
  actions_.clear();
  return true;
}

std::optional<StationEvent> StationController::takeEvent(const std::string& occurredAt) {
  if (state() != StationState::Collecting || actions_.size() < expectedLength()) return std::nullopt;
  sending_ = true;
  return StationEvent{makeIdempotencyKey(config_.deviceId, bootId_, ++eventNumber_), collectedSequence(), occurredAt};
}

void StationController::onEventResult(const EventResult& result) {
  sending_ = false;
  actions_.clear();
  // Після помилки в послідовності команда пробує ще раз; в інших випадках завдання для неї завершено,
  // а нову команду станція дізнається з наступних налаштувань
  if (result.reason != REASON_WRONG_SEQUENCE) config_.activeTeamId.clear();
}
