#pragma once

#include <cstdint>
#include <string>

#include "../graphics/surface.hpp"

namespace blit {

  /// @brief Screen layouts for set_screen_mode().
  enum   ScreenMode  {
    /// Half resolution: 160x120 by default.
    lores,
    /// Full resolution: 320x240 by default.
    hires,
    /// Full resolution with an 8-bit paletted (PixelFormat::P) framebuffer.
    hires_palette
  };
  /// @brief The framebuffer the game draws into during render(). Replaced by set_screen_mode().
  extern Surface      screen;


  /// @brief Engine hook for the game's global `void init()`. The port sets it; games define ::init instead.
  extern void     (*init)             ();
  /// @brief Engine hook for the game's global `void update(uint32_t time)`. The port sets it; games define ::update instead.
  extern void     (*update)           (uint32_t time);
  /// @brief Engine hook for the game's global `void render(uint32_t time)`. The port sets it; games define ::render instead.
  extern void     (*render)           (uint32_t time);

  /// @brief Milliseconds of game time that each update() call advances. Every port runs update() at this fixed rate.
  constexpr uint32_t update_interval_ms = 10;

  /// @brief Choose the screen mode and size, keeping the port's default pixel format.
  /// @param new_mode lores, hires or hires_palette.
  /// @param bounds Framebuffer size in pixels; {0, 0} picks the mode's default (160x120 or 320x240).
  /// Desktop ports accept other sizes up to the window's panel size.
  void set_screen_mode(ScreenMode new_mode, Size bounds = {0, 0});
  /// @brief Choose the screen mode, pixel format and size.
  /// @param new_mode lores, hires or hires_palette.
  /// @param format Framebuffer pixel format, for example PixelFormat::RGB565 or PixelFormat::P.
  /// @param bounds Framebuffer size in pixels; {0, 0} picks the mode's default.
  /// @return false, leaving the current screen unchanged, when the port cannot provide this mode, format or size.
  bool set_screen_mode(ScreenMode new_mode, PixelFormat format, Size bounds = {0, 0});
  /// @brief Set the colours of a paletted (PixelFormat::P) screen.
  /// @param colours Array of colours; entry i becomes palette index i.
  /// @param num_cols Number of entries in `colours`, at most 256.
  void set_screen_palette(const Pen *colours, int num_cols);

  /// @brief Milliseconds since the game started. Wraps after about 49 days; compare times by unsigned subtraction.
  /// @return The current time in milliseconds.
  uint32_t now();
  /// @brief A microsecond counter for short measurements. It wraps; use us_diff() to subtract two readings.
  /// @return The current counter value in microseconds.
  uint32_t now_us();
  /// @brief Microseconds between two now_us() readings, allowing for one wrap of the counter.
  /// @param from The earlier reading.
  /// @param to The later reading.
  /// @return Elapsed microseconds.
  uint32_t us_diff(uint32_t from, uint32_t to);

  /// @brief Read the calendar time as signed Unix seconds (UTC).
  /// This clock can change independently of game time; use now() for elapsed time.
  /// Only the desktop (SDL) port provides it at present.
  /// @param unix_seconds Receives whole seconds since 1970-01-01 00:00:00 UTC.
  /// @return false, leaving the output unchanged, when the port has no wall clock.
  [[nodiscard]] bool get_wall_clock(int64_t &unix_seconds);

  /// @brief A random number from the port's generator. The sequence is not repeatable between runs;
  /// keep your own seeded generator when a game needs repeatable results.
  /// @return A uniformly distributed 32-bit value.
  uint32_t random();

  /// @brief Write text to the debug output unchanged (no newline is added). Prefer log() in new code.
  /// @param message The text to write.
  void debug(std::string message);
  /// @brief Write printf-style formatted text to the debug output (no newline is added). Allocates a temporary
  /// buffer; prefer log() in new code.
  /// @param psFormatString printf-style format string, followed by its arguments.
  /// @return The number of characters written, as vsnprintf returns.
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

  /// @brief Engine step called by the port: runs timers, tweens and any pending fixed updates.
  /// Games do not call this.
  /// @param time The port's current time in milliseconds.
  /// @return Milliseconds until the next fixed update is due.
  int tick(uint32_t time);

  /// @brief The file the game was launched to open, for example a scene passed with `--launch_path` on desktop.
  /// @return The path, or nullptr when the game was launched without one.
  const char *get_launch_path();
}
