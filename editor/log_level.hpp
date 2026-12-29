#pragma once

#include <string_view>

namespace editor {
  /// @brief Severity of one game log line, used to pick its colour in Build / Game Log.
  enum class LogLevel { Normal, Warning, Error };

  /// @brief Classifies one log line by the prefix blit::log() writes for LogLevel::Warning or LogLevel::Error.
  ///
  /// The prefixes must match 32blit/engine/engine.cpp. Matching is case-sensitive and needs the trailing space.
  /// @param line One line, without its newline.
  /// @return Warning for "WARNING: ", Error for "ERROR: ", otherwise Normal.
  inline LogLevel log_level(std::string_view line) {
    if(line.substr(0, 9) == "WARNING: ") return LogLevel::Warning;
    if(line.substr(0, 7) == "ERROR: ") return LogLevel::Error;
    return LogLevel::Normal;
  }
}
