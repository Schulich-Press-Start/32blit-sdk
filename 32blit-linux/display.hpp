/**
 * \file display.hpp
 * \brief Screen output, through DRM/KMS or the framebuffer device.
 *
 * Two backends behind one set of functions:
 * - **DRM/KMS** (display_drm.cpp, the default): two buffers and page flips,
 *   so frames change only at the panel's vertical blank (no tearing) and
 *   presenting waits for the panel's refresh.
 * - **fbdev** (display_fb.cpp, the fallback): writes straight into
 *   `/dev/fb0`. Frames can tear; coarse-timer kernels use an earlier predicted
 *   vblank wake when supported, otherwise a timed sleep.
 *
 * The game's screen is shown at the largest whole-number scale that fits
 * the panel, centred with black borders (screen_fit.hpp). Both backends use
 * the same conversion code (panel.cpp). With DRM, the display engine can do
 * the scale step instead of the CPU (ScalerMode).
 *
 * Main loop use: render and present a frame only when display_ready() and
 * at least display_frame_interval_us() have passed since the last one; sleep
 * with display_wait(), which wakes early when a page flip completes.
 */
#pragma once

#include <cstdint>

#include "engine/api_private.hpp"

namespace blit_linux {

  /** \brief Which backend display_init() uses (`--display` option). */
  enum class DisplayBackend {
    /// DRM, or fbdev if DRM can't be used (the reason is printed).
    automatic,
    drm,
    fbdev,
  };

  /**
   * \brief Whether the display engine does the scale step (`--scaler` option, DRM only).
   *
   * With the display engine scaling, the game's screen is converted into the
   * buffer at 1x and a plane scales it to fit the panel, so the CPU writes
   * scale² times fewer pixels. Display engines may smooth the scaled pixels,
   * which blurs pixel art; `automatic` only uses it when the driver offers
   * nearest-neighbour filtering.
   */
  enum class ScalerMode {
    /// The display engine when it can scale this size and keep pixels sharp; otherwise the CPU.
    automatic,
    /// The display engine whenever it accepts the size, even if it may smooth pixels.
    on,
    /// Always the CPU.
    off,
  };

  /**
   * \brief Parse a `--display` value.
   * \param name `auto`, `drm` or `fbdev`.
   * \return false for anything else.
   */
  bool parse_display_backend(const char *name, DisplayBackend &backend);

  /**
   * \brief Parse a `--scaler` value.
   * \param name `auto`, `on` or `off`.
   * \return false for anything else.
   */
  bool parse_scaler_mode(const char *name, ScalerMode &scaler);

  /**
   * \brief Open the display and clear it to black.
   * \param scaler Used by the DRM backend; fbdev always scales on the CPU.
   * \return false if no backend could be used (reasons printed to stderr).
   */
  bool display_init(DisplayBackend backend, ScalerMode scaler);

  /** \brief Visible panel size in pixels; 0x0 before display_init() succeeds. */
  blit::Size display_size();

  /**
   * \brief Shortest time between presented frames.
   *
   * fbdev: 1/60 s software ceiling. DRM: just under the panel's refresh
   * period; vblank does the pacing, this only caps the rate where vblank is
   * fake (virtual GPUs).
   */
  uint64_t display_frame_interval_us();

  /** \brief True when display_present() can take a frame without waiting (no page flip still pending). */
  bool display_ready();

  /**
   * \brief Convert one game frame to the panel's format and show it.
   *
   * DRM: draws into the hidden buffer and queues a page flip to it. If a flip
   * is still pending, waits for it first.
   *
   * \param frame The game's screen: data, size, pixel format (`RGB`,
   *              `RGB565` or `P`) and palette (for `P`). Its size must fit
   *              the panel (set_screen_mode_format() only accepts sizes that do).
   */
  void display_present(const blit::SurfaceInfo &frame);

  /** \brief Request an idle delay; may wake on a flip, fbdev vblank or signal. Kernel scheduling can overrun it. */
  void display_wait(uint64_t timeout_us);

  /**
   * \brief Give the screen back: restore what was shown before (DRM) or clear it (fbdev), and close the device.
   *
   * Call before restoring the text console. Safe to call more than once.
   */
  void display_shutdown();
}
