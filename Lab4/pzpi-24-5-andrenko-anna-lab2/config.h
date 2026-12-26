#pragma once

#include <cstdint>

// Початкові налаштування IoT-станції та виводи плати.
// Адресу сервера й ключ можна змінити під час роботи командами консолі (help).

namespace defaults {
constexpr char WIFI_SSID[] = "Wokwi-GUEST";
constexpr char WIFI_PASSWORD[] = "";
constexpr char SERVER_URL[] = "https://example.trycloudflare.com";
constexpr char DEVICE_KEY[] = "";
}  // namespace defaults

namespace pins {
constexpr uint8_t REED_SWITCH = 27;  // замкнений на GND – скриньку закрито
constexpr uint8_t BUTTON = 26;       // замкнений на GND – кнопку натиснуто
constexpr uint8_t I2C_SDA = 21;
constexpr uint8_t I2C_SCL = 22;
constexpr uint8_t LED_RED = 25;
constexpr uint8_t LED_GREEN = 33;
constexpr uint8_t LED_BLUE = 32;
constexpr uint8_t BUZZER = 18;
}  // namespace pins

constexpr uint32_t SAMPLE_PERIOD_MS = 10;  // період опитування датчиків
