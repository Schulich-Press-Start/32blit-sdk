#include "../log_level.hpp"
#include "check.hpp"

namespace {
  using editor::LogLevel;
  using editor::log_level;

  void blit_log_prefixes_select_warning_and_error() {
    CHECK(log_level("WARNING: low health") == LogLevel::Warning);
    CHECK(log_level("ERROR: save failed") == LogLevel::Error);
    CHECK(log_level("score 10") == LogLevel::Normal);
    CHECK(log_level("") == LogLevel::Normal);
  }

  void prefixes_count_only_at_the_start_in_capitals_with_a_space() {
    CHECK(log_level("WARNINGS: 3") == LogLevel::Normal);
    CHECK(log_level("warning: x") == LogLevel::Normal);
    CHECK(log_level("player ERROR: x") == LogLevel::Normal);
    CHECK(log_level("ERROR:") == LogLevel::Normal);
  }
}

int main() {
  blit_log_prefixes_select_warning_and_error();
  prefixes_count_only_at_the_start_in_capitals_with_a_space();
  std::puts("Log level tests passed");
  return EXIT_SUCCESS;
}
