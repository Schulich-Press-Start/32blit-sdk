#pragma once

#include <string_view>

namespace editor {
  /// @brief Severity of one game log line, used to pick its colour in Build / Game Log.
  enum class LogLevel { Normal, Warning, Error };

  /// @brief Classifies one line of a build or of the game.
  ///
  /// Game lines are known by the prefix blit::log() writes, which must match 32blit/engine/engine.cpp. Compiler, linker
  /// and MSBuild lines name the severity after a colon, as in "game.cpp(3,1): error C2065: ..." or "game.cpp:3:1: error: ...".
  /// Matching is case-sensitive.
  /// @param line One line, without its newline.
  /// @return Its severity; Normal for anything else.
  inline LogLevel log_level(std::string_view line) {
    if(line.substr(0, 9) == "WARNING: ") return LogLevel::Warning;
    if(line.substr(0, 7) == "ERROR: ") return LogLevel::Error;
    if(line.substr(0, 11) == "CMake Error") return LogLevel::Error;
    if(line.substr(0, 13) == "CMake Warning") return LogLevel::Warning;
    for(const std::string_view mark : {": error ", ": error:", ": fatal error"})
      if(line.find(mark) != line.npos) return LogLevel::Error;
    for(const std::string_view mark : {": warning ", ": warning:"})
      if(line.find(mark) != line.npos) return LogLevel::Warning;
    return LogLevel::Normal;
  }
}
