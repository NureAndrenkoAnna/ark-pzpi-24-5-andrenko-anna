#pragma once

#include <memory>
#include <string>

#include "protocol.h"
#include "settings_store.h"

/// Повідомлення мережевої задачі для основного циклу.
struct LinkMessage {
  enum class Kind { Config, ConnectionLost, EventDone, RetryScheduled };

  Kind kind;
  StationConfig config;      // Config
  EventResult result;        // EventDone
  std::string error;         // ConnectionLost, RetryScheduled
  uint32_t retryInMs = 0;    // RetryScheduled
};

/// Зв'язок із сервером через HTTPS. Працює в окремій задачі FreeRTOS на іншому ядрі,
/// тому очікування відповіді не заважає опитувати датчики.
class ServerLink {
 public:
  void begin(const SettingsStore& store);

  /// Передає подію на надсилання. Подія надсилається, доки сервер не відповість.
  void send(const StationEvent& event);
  /// Наступне повідомлення або nullptr; не чекає.
  std::unique_ptr<LinkMessage> receive();

 private:
  void* outgoing_ = nullptr;  // черга FreeRTOS: StationEvent*
  void* incoming_ = nullptr;  // черга FreeRTOS: LinkMessage*
};
