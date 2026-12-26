#include "server_link.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>
#include <esp_task_wdt.h>

#include <optional>

// Перелік кореневих сертифікатів, який входить до складу ESP-IDF
extern const uint8_t CA_BUNDLE_START[] asm("_binary_x509_crt_bundle_start");
extern const uint8_t CA_BUNDLE_END[] asm("_binary_x509_crt_bundle_end");

namespace {
constexpr uint32_t TASK_STACK_BYTES = 16384;  // TLS потребує великого стека
constexpr UBaseType_t TASK_PRIORITY = 1;
constexpr BaseType_t NETWORK_CORE = 0;
constexpr UBaseType_t OUTGOING_CAPACITY = 1;  // станція чекає рішення щодо однієї події
constexpr UBaseType_t INCOMING_CAPACITY = 8;

constexpr uint32_t WIFI_TIMEOUT_MS = 15000;
constexpr uint32_t WIFI_CHECK_MS = 100;
constexpr uint32_t EVENT_WAIT_MS = 100;
constexpr uint16_t HTTP_TIMEOUT_MS = 15000;
constexpr unsigned long HANDSHAKE_TIMEOUT_S = 120;  // перевірка сертифіката в симуляторі повільна

constexpr uint32_t WATCHDOG_TIMEOUT_MS = 180000;

constexpr char CONFIG_PATH[] = "/api/devices/me/config";
constexpr char EVENTS_PATH[] = "/api/events";
constexpr char TIME_SERVER[] = "pool.ntp.org";

/// Мережева задача: підключення до Wi-Fi, запит налаштувань і доставка подій.
class NetworkTask {
 public:
  NetworkTask(const SettingsStore& store, QueueHandle_t outgoing, QueueHandle_t incoming)
      : store_(store), outgoing_(outgoing), incoming_(incoming) {}

  [[noreturn]] void run() {
    tls_.setCACertBundle(CA_BUNDLE_START, CA_BUNDLE_END - CA_BUNDLE_START);
    tls_.setHandshakeTimeout(HANDSHAKE_TIMEOUT_S);
    while (true) {
      const Settings settings = store_.current();
      if (!ensureWifi(settings)) {
        reportConnectionLost("Wi-Fi: " + settings.wifiSsid);
        continue;
      }
      if (pending_) {
        deliver(settings);
      } else if (configDue(settings)) {
        requestConfig(settings);
      }
      if (!pending_) waitForEvent();
    }
  }

 private:
  struct Response {
    int code;
    std::string body;
  };

  bool ensureWifi(const Settings& settings) {
    const bool sameNetwork = settings.wifiSsid == ssid_ && settings.wifiPassword == password_;
    if (sameNetwork && WiFi.status() == WL_CONNECTED) return true;

    ssid_ = settings.wifiSsid;
    password_ = settings.wifiPassword;
    tls_.stop();
    WiFi.disconnect();
    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid_.c_str(), password_.c_str());
    for (uint32_t waited = 0; waited < WIFI_TIMEOUT_MS; waited += WIFI_CHECK_MS) {
      if (WiFi.status() == WL_CONNECTED) {
        configTime(0, 0, TIME_SERVER);  // час потрібен лише для позначки події, тому очікування немає
        return true;
      }
      delay(WIFI_CHECK_MS);
    }
    return false;
  }

  bool configDue(const Settings& settings) const {
    const uint32_t periodMs = static_cast<uint32_t>(settings.pollS) * 1000;
    return !configRequested_ || millis() - configRequestedMs_ >= periodMs;
  }

  void requestConfig(const Settings& settings) {
    const Response response = request(settings, CONFIG_PATH, nullptr);
    configRequested_ = true;
    configRequestedMs_ = millis();

    auto message = std::make_unique<LinkMessage>();
    message->kind = LinkMessage::Kind::Config;
    if (response.code == HTTP_CODE_OK && parseConfig(response.body, message->config)) {
      post(std::move(message));
    } else {
      reportConnectionLost(describeFailure(response));
    }
  }

  void deliver(const Settings& settings) {
    const std::string body = buildEventBody(*pending_);
    const Response response = request(settings, EVENTS_PATH, &body);

    auto message = std::make_unique<LinkMessage>();
    message->kind = LinkMessage::Kind::EventDone;
    const DeliveryStatus status = classifyResponse(response.code);
    if (status == DeliveryStatus::Refused) {
      message->result = parseProblem(response.body, response.code);
    } else if (status == DeliveryStatus::Retry || !parseEventResult(response.body, message->result)) {
      scheduleRetry(describeFailure(response));
      return;
    }
    pending_.reset();
    attempt_ = 0;
    configRequested_ = false;  // після рішення сервера налаштування могли змінитися
    post(std::move(message));
  }

  void scheduleRetry(const std::string& error) {
    const float randomUnit = static_cast<float>(esp_random()) / static_cast<float>(UINT32_MAX);
    const uint32_t delayMs = retryDelayMs(attempt_++, randomUnit);
    auto message = std::make_unique<LinkMessage>();
    message->kind = LinkMessage::Kind::RetryScheduled;
    message->error = error;
    message->retryInMs = delayMs;
    post(std::move(message));
    delay(delayMs);
  }

  /// Виконує GET, якщо тіла немає, інакше POST. З'єднання TLS використовується повторно.
  Response request(const Settings& settings, const char* path, const std::string* body) {
    std::string url = settings.serverUrl;
    if (url.back() == '/') url.pop_back();
    // Відкрите з'єднання веде до попереднього сервера, тому після зміни адреси його треба закрити
    if (url != connectedUrl_) tls_.stop();
    connectedUrl_ = url;
    http_.setReuse(true);
    http_.setTimeout(HTTP_TIMEOUT_MS);
    http_.setConnectTimeout(HTTP_TIMEOUT_MS);
    http_.setUserAgent("QuestStation/1.0");
    if (!http_.begin(tls_, (url + path).c_str())) return {HTTPC_ERROR_CONNECTION_REFUSED, ""};
    http_.addHeader("X-Device-Key", settings.deviceKey.c_str());
    http_.addHeader("Accept-Language", settings.isUkrainian() ? "uk" : "en-US");
    http_.addHeader("Content-Type", "application/json");

    Response response;
    response.code = body == nullptr ? http_.GET() : http_.POST(String(body->c_str()));
    if (response.code > 0) response.body = http_.getString().c_str();
    http_.end();
    return response;
  }

  static std::string describeFailure(const Response& response) {
    if (response.code <= 0) return HTTPClient::errorToString(response.code).c_str();
    const EventResult problem = parseProblem(response.body, response.code);
    return problem.reasonText.empty() ? "HTTP " + std::to_string(response.code) : problem.reasonText;
  }

  void waitForEvent() {
    StationEvent* event = nullptr;
    if (xQueueReceive(outgoing_, &event, pdMS_TO_TICKS(EVENT_WAIT_MS)) == pdTRUE) pending_.reset(event);
  }

  void reportConnectionLost(const std::string& error) {
    auto message = std::make_unique<LinkMessage>();
    message->kind = LinkMessage::Kind::ConnectionLost;
    message->error = error;
    post(std::move(message));
  }

  void post(std::unique_ptr<LinkMessage> message) {
    LinkMessage* raw = message.release();
    xQueueSend(incoming_, &raw, portMAX_DELAY);
  }

  const SettingsStore& store_;
  QueueHandle_t outgoing_;
  QueueHandle_t incoming_;
  NetworkClientSecure tls_;
  HTTPClient http_;
  std::string ssid_;
  std::string password_;
  std::string connectedUrl_;
  std::unique_ptr<StationEvent> pending_;
  unsigned attempt_ = 0;
  bool configRequested_ = false;
  uint32_t configRequestedMs_ = 0;
};

/// Перевірка сертифіката в симуляторі займає ядро довше, ніж типові 5 с сторожового таймера,
/// і він перезапускав станцію. Довший час зберігає захист від справжнього зависання.
void extendWatchdog() {
  esp_task_wdt_config_t config = {};
  config.timeout_ms = WATCHDOG_TIMEOUT_MS;
  config.idle_core_mask = 1U << NETWORK_CORE;
  config.trigger_panic = true;
  esp_task_wdt_reconfigure(&config);
}
}  // namespace

void ServerLink::begin(const SettingsStore& store) {
  outgoing_ = xQueueCreate(OUTGOING_CAPACITY, sizeof(StationEvent*));
  incoming_ = xQueueCreate(INCOMING_CAPACITY, sizeof(LinkMessage*));
  extendWatchdog();
  // Задача працює до вимкнення станції, тому об'єкт не видаляється
  auto* task = new NetworkTask(store, static_cast<QueueHandle_t>(outgoing_), static_cast<QueueHandle_t>(incoming_));
  xTaskCreatePinnedToCore([](void* argument) { static_cast<NetworkTask*>(argument)->run(); }, "network",
                          TASK_STACK_BYTES, task, TASK_PRIORITY, nullptr, NETWORK_CORE);
}

void ServerLink::send(const StationEvent& event) {
  auto* copy = new StationEvent(event);
  xQueueSend(static_cast<QueueHandle_t>(outgoing_), &copy, portMAX_DELAY);
}

std::unique_ptr<LinkMessage> ServerLink::receive() {
  LinkMessage* message = nullptr;
  xQueueReceive(static_cast<QueueHandle_t>(incoming_), &message, 0);
  return std::unique_ptr<LinkMessage>(message);
}
