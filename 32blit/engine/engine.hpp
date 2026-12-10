#pragma once

#include <cstdint>
#include <string>

#include "../graphics/surface.hpp"

namespace blit {

  enum   ScreenMode  { lores, hires, hires_palette };
  extern Surface      screen;


  extern void     (*init)             ();
  extern void     (*update)           (uint32_t time);
  extern void     (*render)           (uint32_t time);

  /// @brief Milliseconds of game time that each update() call advances. Every port runs update() at this fixed rate.
  constexpr uint32_t update_interval_ms = 10;

  void set_screen_mode(ScreenMode new_mode, Size bounds = {0, 0});
  bool set_screen_mode(ScreenMode new_mode, PixelFormat format, Size bounds = {0, 0});
  void set_screen_palette(const Pen *colours, int num_cols);

  uint32_t now();
  uint32_t now_us();
  uint32_t us_diff(uint32_t from, uint32_t to);

  /// Reads signed Unix seconds (UTC). Returns false and leaves the output unchanged if unavailable.
  /// This clock can change independently of game time; use now() for elapsed time.
  [[nodiscard]] bool get_wall_clock(int64_t &unix_seconds);

  uint32_t random();

  void debug(std::string message);
  int debugf(const char * psFormatString, ...);

  /// @brief Severity of a log line. Warning and Error lines are prefixed so the editor can colour them.
  enum class LogLevel { Info, Warning, Error };

  /// @brief Writes one Info line to the game log, shown as it happens on every target.
  ///
  /// Works like printf and adds the newline itself. A line keeps at most 254 characters, counting the "WARNING: " or
  /// "ERROR: " prefix; longer messages are cut short.
  /// @param format printf-style format string, followed by its arguments.
  void log(const char *format, ...);
  /// @brief Writes one line at the given level. Warning lines start with "WARNING: " and show in yellow in the
  /// editor's Build / Game Log; Error lines start with "ERROR: " and show in red.
  /// @param level Info, Warning, or Error.
  /// @param format printf-style format string, followed by its arguments.
  void log(LogLevel level, const char *format, ...);

  int tick(uint32_t time);

  const char *get_launch_path();
}
