#pragma once

#include <string>

// Engine API stub shared by the game_scene module tests (module_test_api.cpp).
namespace module_test {
  /// @brief Directory returned as the HAL save path; empty means unavailable.
  extern std::string save_path;
  /// @brief Lines written through blit::log since the last reset_log().
  extern int log_count;
  /// @brief The most recent line written through blit::log.
  extern std::string last_log;
  /// @brief Forget logged lines.
  void reset_log();
}
