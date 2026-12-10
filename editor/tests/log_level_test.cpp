#include "../log_level.hpp"

// Exit codes: 1 prefixed lines, 2 plain lines, 3 near-miss prefixes.
int main() {
  using editor::LogLevel;
  using editor::log_level;
  // The prefixes blit::log() writes for LogLevel::Warning and LogLevel::Error select the warning and error colours.
  if(log_level("WARNING: low health") != LogLevel::Warning || log_level("ERROR: save failed") != LogLevel::Error) return 1;
  // Plain blit::log() lines and empty lines keep the normal colour.
  if(log_level("score 10") != LogLevel::Normal || log_level("") != LogLevel::Normal) return 2;
  // A prefix only counts at the start, in capitals, with its trailing space.
  if(log_level("WARNINGS: 3") != LogLevel::Normal || log_level("warning: x") != LogLevel::Normal ||
     log_level("player ERROR: x") != LogLevel::Normal || log_level("ERROR:") != LogLevel::Normal) return 3;
  return 0;
}
