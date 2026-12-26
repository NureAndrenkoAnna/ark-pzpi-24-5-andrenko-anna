// IoT-станція програмної системи для організації та проведення квестів.
// Розпізнає дії гравців з реквізитом і надсилає їх серверу. Команда консолі help показує довідку.

#include <time.h>

#include <memory>

#include "board.h"
#include "config.h"
#include "console.h"
#include "server_link.h"
#include "settings_store.h"
#include "signal_processing.h"
#include "station_controller.h"

namespace {
SettingsStore store;
Settings settings;  // копія для основного циклу, щоб не блокувати м'ютекс для кожного виміру
Sensors sensors;
Indicator indicator;
ServerLink serverLink;
LineReader lineReader;

Debouncer boxOpen;
Debouncer buttonPressed;
TiltDetector tiltDetector;
std::unique_ptr<Calibrator> calibrator;  // існує лише під час калібрування
std::unique_ptr<StationController> controller;

bool hasAccelerometer = false;
StationState shownState = StationState::Offline;
std::string lastError;

/// Вибирає текст мовою станції.
const char* text(const char* ukrainian, const char* english) { return settings.isUkrainian() ? ukrainian : english; }

const char* stateText(StationState state) {
  switch (state) {
    case StationState::Offline:
      return text("немає зв'язку із сервером", "no connection to the server");
    case StationState::NotReady:
      return text("станцію не прив'язано або сесія не триває", "not bound or the session is not running");
    case StationState::WaitingTeam:
      return text("очікування команди", "waiting for a team");
    case StationState::Collecting:
      return text("завдання розпочато, виконуйте дії", "task started, perform the actions");
    case StationState::Sending:
      return text("перевірка на сервері", "checking on the server");
  }
  return "";
}

/// Поточний час UTC у форматі ISO 8601 або порожній рядок, якщо годинник ще не синхронізовано.
std::string currentTimeUtc() {
  constexpr time_t FIRST_VALID_TIME = 1767225600;  // 2026-01-01
  const time_t now = time(nullptr);
  if (now < FIRST_VALID_TIME) return "";
  tm parts;
  gmtime_r(&now, &parts);
  char buffer[24];
  strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &parts);
  return buffer;
}

void startCalibration() {
  calibrator = std::make_unique<Calibrator>();
  Serial.println(text("Калібрування: не рухайте реквізит", "Calibration: keep the prop still"));
}

void continueCalibration(const Vector3& sample) {
  const Calibrator::Status status = calibrator->add(sample);
  if (status == Calibrator::Status::Collecting) return;
  if (status == Calibrator::Status::Unstable) {
    Serial.println(text("Реквізит рухався, калібрування повторюється", "The prop moved, calibration restarts"));
    startCalibration();
    return;
  }
  const Vector3 reference = calibrator->mean();
  tiltDetector.setReference(reference);
  store.saveReference(reference);
  Serial.printf(text("Опорне положення: (%.2f; %.2f; %.2f) g, відхилення %.3f g\n",
                     "Reference position: (%.2f, %.2f, %.2f) g, deviation %.3f g\n"),
                reference.x, reference.y, reference.z, calibrator->deviation());
  calibrator.reset();
}

void handleAction(Action action, uint32_t now) {
  if (!controller->onAction(action, now)) {
    Serial.printf(text("Дію %s не враховано: %s\n", "Action %s ignored: %s\n"), actionName(action),
                  stateText(controller->state()));
    return;
  }
  indicator.signalAction();
  Serial.printf(text("Дія: %s. Послідовність: %s\n", "Action: %s. Sequence: %s\n"), actionName(action),
                controller->collectedSequence().c_str());
  if (const auto event = controller->takeEvent(currentTimeUtc())) {
    Serial.printf(text("Надсилання події %s\n", "Sending event %s\n"), event->idempotencyKey.c_str());
    serverLink.send(*event);
  }
}

void readSensors(uint32_t now) {
  const auto debounceMs = static_cast<uint32_t>(settings.debounceMs);
  if (boxOpen.update(sensors.isBoxOpen(), now, debounceMs) && boxOpen.state()) handleAction(Action::Open, now);
  if (buttonPressed.update(sensors.isButtonPressed(), now, debounceMs) && buttonPressed.state())
    handleAction(Action::Press, now);

  if (!hasAccelerometer) return;
  const auto acceleration = sensors.readAcceleration();
  if (!acceleration) return;
  if (calibrator) {
    continueCalibration(*acceleration);
    return;
  }
  const TiltDetector::Parameters parameters{static_cast<float>(settings.tiltDegrees),
                                            static_cast<uint32_t>(settings.tiltHoldMs),
                                            static_cast<float>(settings.filterMs)};
  if (tiltDetector.update(*acceleration, now, SAMPLE_PERIOD_MS, parameters)) handleAction(Action::Tilt, now);
}

void showResult(const EventResult& result, uint32_t now) {
  indicator.signalResult(result.accepted, now);
  if (result.accepted) {
    Serial.printf(text("Сервер зарахував завдання: +%d балів\n", "The server accepted the task: +%d points\n"),
                  result.points);
  } else {
    const std::string& reason = result.reasonText.empty() ? result.reason : result.reasonText;
    Serial.printf(text("Сервер відхилив подію: %s\n", "The server rejected the event: %s\n"), reason.c_str());
  }
}

void showError(const std::string& error) {
  if (error == lastError) return;  // та сама помилка виводиться один раз
  lastError = error;
  Serial.printf(text("Помилка зв'язку: %s\n", "Connection error: %s\n"), error.c_str());
}

void readMessages(uint32_t now) {
  while (const auto message = serverLink.receive()) {
    switch (message->kind) {
      case LinkMessage::Kind::Config:
        lastError.clear();
        controller->onConfig(message->config);
        break;
      case LinkMessage::Kind::ConnectionLost:
        controller->onConnectionLost();
        showError(message->error);
        break;
      case LinkMessage::Kind::EventDone:
        controller->onEventResult(message->result);
        showResult(message->result, now);
        break;
      case LinkMessage::Kind::RetryScheduled:
        Serial.printf(text("Подію не доставлено (%s), повтор через %.1f с\n", "Not delivered (%s), retry in %.1f s\n"),
                      message->error.c_str(), message->retryInMs / 1000.0F);
        break;
    }
  }
}

void showStatus() {
  const StationConfig& config = controller->config();
  Serial.printf(text("Стан: %s\nСтанція: %s\n", "State: %s\nStation: %s\n"), stateText(controller->state()),
                config.stationTitle.empty() ? "-" : config.stationTitle.c_str());
  Serial.printf(text("Скриньку %s, кнопку %s, кут нахилу %.1f°\n", "Box %s, button %s, tilt angle %.1f°\n"),
                boxOpen.state() ? text("відкрито", "open") : text("закрито", "closed"),
                buttonPressed.state() ? text("натиснуто", "pressed") : text("відпущено", "released"),
                tiltDetector.angleDegrees());
}

void changeSetting(const ConsoleCommand& command) {
  Settings changed = settings;
  switch (applySetting(changed, command.name, command.value)) {
    case SetStatus::Changed:
      store.save(changed);
      settings = changed;
      Serial.printf(text("Збережено: %s\n", "Saved: %s\n"), command.name.c_str());
      break;
    case SetStatus::UnknownName:
      Serial.printf(text("Невідоме налаштування: %s\n", "Unknown setting: %s\n"), command.name.c_str());
      break;
    case SetStatus::InvalidValue:
      Serial.printf(text("Неприпустиме значення для %s\n", "Invalid value for %s\n"), command.name.c_str());
      break;
  }
}

void execute(const ConsoleCommand& command) {
  switch (command.type) {
    case ConsoleCommand::Type::Help:
      Serial.println(helpText(settings).c_str());
      break;
    case ConsoleCommand::Type::Show:
      Serial.println(settingsText(settings).c_str());
      break;
    case ConsoleCommand::Type::Status:
      showStatus();
      break;
    case ConsoleCommand::Type::Set:
      changeSetting(command);
      break;
    case ConsoleCommand::Type::Calibrate:
      if (hasAccelerometer) startCalibration();
      break;
    case ConsoleCommand::Type::Reset:
      store.reset();
      settings = store.current();
      Serial.println(text("Початкові налаштування відновлено", "Default settings restored"));
      if (hasAccelerometer) startCalibration();
      break;
    case ConsoleCommand::Type::Restart:
      ESP.restart();
      break;
    case ConsoleCommand::Type::Unknown:
      Serial.println(text("Невідома команда. Введіть help", "Unknown command. Type help"));
      break;
  }
}

void readConsole() {
  while (Serial.available() > 0) {
    if (const auto line = lineReader.add(static_cast<char>(Serial.read()))) execute(parseCommand(*line));
  }
}

void showStateChange() {
  const StationState state = controller->state();
  if (state == shownState) return;
  shownState = state;
  Serial.printf(text("Стан: %s\n", "State: %s\n"), stateText(state));
}
}  // namespace

void setup() {
  Serial.begin(115200);
  store.begin();
  settings = store.current();
  controller = std::make_unique<StationController>(esp_random());

  indicator.begin();
  hasAccelerometer = sensors.begin();
  // Початкове положення контактів не вважається дією гравця
  boxOpen = Debouncer(sensors.isBoxOpen());
  buttonPressed = Debouncer(sensors.isButtonPressed());

  Serial.println(text("IoT-станція квесту. Команда help показує довідку", "Quest IoT station. Type help for commands"));
  if (!hasAccelerometer) {
    Serial.println(text("Акселерометр не відповідає", "The accelerometer does not respond"));
  } else if (const auto reference = store.loadReference()) {
    tiltDetector.setReference(*reference);
  } else {
    startCalibration();
  }
  serverLink.begin(store);
}

void loop() {
  static TickType_t lastWake = xTaskGetTickCount();
  vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(SAMPLE_PERIOD_MS));

  const uint32_t now = millis();
  readConsole();
  readMessages(now);
  readSensors(now);
  if (controller->resetIfIdle(now, static_cast<uint32_t>(settings.sequenceTimeoutS) * 1000))
    Serial.println(text("Занадто довга пауза, почніть спочатку", "The pause was too long, start again"));
  showStateChange();
  indicator.update(controller->state(), now);
}
