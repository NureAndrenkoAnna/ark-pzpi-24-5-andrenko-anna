#include "console.h"

namespace {
constexpr std::size_t MAX_LINE_LENGTH = 200;
constexpr char SPACES[] = " \t";

/// Відокремлює перше слово; у rest залишається решта рядка без крайніх пробілів.
std::string takeWord(std::string& rest) {
  const auto start = rest.find_first_not_of(SPACES);
  if (start == std::string::npos) {
    rest.clear();
    return "";
  }
  const auto end = rest.find_first_of(SPACES, start);
  const std::string word = rest.substr(start, end == std::string::npos ? std::string::npos : end - start);
  const auto next = end == std::string::npos ? std::string::npos : rest.find_first_not_of(SPACES, end);
  rest = next == std::string::npos ? "" : rest.substr(next, rest.find_last_not_of(SPACES) - next + 1);
  return word;
}
}  // namespace

ConsoleCommand parseCommand(const std::string& line) {
  using Type = ConsoleCommand::Type;
  static constexpr struct {
    const char* word;
    Type type;
  } COMMANDS[] = {
      {"help", Type::Help},           {"show", Type::Show},   {"status", Type::Status},   {"set", Type::Set},
      {"calibrate", Type::Calibrate}, {"reset", Type::Reset}, {"restart", Type::Restart},
  };

  ConsoleCommand command;
  std::string rest = line;
  const std::string word = takeWord(rest);
  for (const auto& item : COMMANDS) {
    if (word == item.word) command.type = item.type;
  }
  if (command.type == Type::Set) {
    command.name = takeWord(rest);
    command.value = rest;
    if (command.name.empty()) command.type = Type::Unknown;
  }
  return command;
}

std::string helpText(const Settings& settings) {
  if (settings.isUkrainian()) {
    return "Команди:\n"
           "  show                   показати налаштування\n"
           "  status                 стан станції та датчиків\n"
           "  set <назва> <значення> змінити налаштування\n"
           "  calibrate              запам'ятати поточне положення як опорне\n"
           "  reset                  повернути початкові налаштування\n"
           "  restart                перезапустити станцію";
  }
  return "Commands:\n"
         "  show                show settings\n"
         "  status              station and sensor state\n"
         "  set <name> <value>  change a setting\n"
         "  calibrate           use the current position as the reference\n"
         "  reset               restore default settings\n"
         "  restart             restart the station";
}

std::string settingsText(const Settings& settings) {
  std::string text = settings.isUkrainian() ? "Налаштування:" : "Settings:";
  for (const auto& item : TEXT_SETTINGS) {
    const std::string& value = settings.*item.field;
    text += std::string("\n  ") + item.name + " = " + (item.isSecret ? maskSecret(value) : value);
  }
  for (const auto& item : NUMERIC_SETTINGS) {
    text += std::string("\n  ") + item.name + " = " + std::to_string(settings.*item.field) + "  [" +
            std::to_string(item.minimum) + ".." + std::to_string(item.maximum) + "]";
  }
  return text;
}

std::optional<std::string> LineReader::add(char symbol) {
  if (symbol == '\n' || symbol == '\r') {
    if (line_.empty()) return std::nullopt;
    std::string complete;
    complete.swap(line_);
    return complete;
  }
  if (line_.size() < MAX_LINE_LENGTH) line_ += symbol;
  return std::nullopt;
}
