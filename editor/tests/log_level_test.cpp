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

  void compiler_linker_and_cmake_lines_have_a_level() {
    CHECK(log_level("C:\\game\\game.cpp(12,5): error C2065: 'x': undeclared identifier [C:\\game\\game.vcxproj]") == LogLevel::Error);
    CHECK(log_level("/game/game.cpp:12:5: error: 'x' was not declared in this scope") == LogLevel::Error);
    CHECK(log_level("game.obj : fatal error LNK1120: 1 unresolved externals") == LogLevel::Error);
    CHECK(log_level("game.cpp(3,1): warning C4100: 'x': unreferenced parameter") == LogLevel::Warning);
    CHECK(log_level("CMake Error at CMakeLists.txt:3 (find_package):") == LogLevel::Error);
    CHECK(log_level("CMake Warning (dev) at CMakeLists.txt:3:") == LogLevel::Warning);
    CHECK(log_level("  error_screen.cpp") == LogLevel::Normal);
    CHECK(log_level("    0 Error(s)") == LogLevel::Normal);
  }
}

int main() {
  blit_log_prefixes_select_warning_and_error();
  prefixes_count_only_at_the_start_in_capitals_with_a_space();
  compiler_linker_and_cmake_lines_have_a_level();
  std::puts("Log level tests passed");
  return EXIT_SUCCESS;
}
