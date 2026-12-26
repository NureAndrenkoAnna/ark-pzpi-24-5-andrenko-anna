#pragma once

#include <optional>
#include <string>

#include "settings.h"

/// Команда налаштування, введена в послідовний порт.
struct ConsoleCommand {
  enum class Type { Help, Show, Status, Set, Calibrate, Reset, Restart, Unknown };

  Type type = Type::Unknown;
  std::string name;   // назва налаштування для Set
  std::string value;  // нове значення для Set
};

/// Розбирає рядок виду «set tilt 40».
ConsoleCommand parseCommand(const std::string& line);

/// Довідка мовою станції.
std::string helpText(const Settings& settings);

/// Перелік налаштувань; секретні значення приховано.
std::string settingsText(const Settings& settings);

/// Накопичує символи до кінця рядка.
class LineReader {
 public:
  /// Повертає рядок, коли отримано символ його завершення.
  std::optional<std::string> add(char symbol);

 private:
  std::string line_;
};
