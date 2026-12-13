#pragma once

#include <cstdint>
#include <cstdio>
#include <string_view>

#include "graphics/surface.hpp"

namespace blit {

  /// @brief Completed game renders per second, measured over windows of at least one second.
  /// The first completion establishes the clock anchor. Each later completion counts
  /// one interval, including the completion closing a window. Pass a real monotonic
  /// millisecond clock, not simulation time. Unsigned clock wrap is supported; a
  /// backwards clock or a gap of at least 2^31 ms starts a new measurement.
  /// A pause is included in the next measured rate. Without another completion the
  /// last measurement remains available; reset() clears it when ending a session.
  class FrameRateCounter {
  public:
    /// @brief Record one completed render.
    /// @param actual_monotonic_ms Wall-clock milliseconds when the render completed.
    void frame(uint32_t actual_monotonic_ms) {
      if(!started_) {
        anchor_ms_ = last_ms_ = actual_monotonic_ms;
        started_ = true;
        return;
      }

      // Unsigned differences of 2^31 or more mean the clock went backwards (or a huge gap).
      if(actual_monotonic_ms - last_ms_ >= (uint32_t(1) << 31)) {
        reset();
        frame(actual_monotonic_ms);
        return;
      }
      last_ms_ = actual_monotonic_ms;
      ++intervals_;
      const uint32_t elapsed_ms = actual_monotonic_ms - anchor_ms_;
      if(elapsed_ms < 1000)
        return;

      fps_tenths_ = static_cast<uint32_t>((uint64_t(intervals_) * 10000 + elapsed_ms / 2) / elapsed_ms);
      std::snprintf(label_, sizeof(label_), "Render FPS %lu.%lu",
        static_cast<unsigned long>(fps_tenths_ / 10),
        static_cast<unsigned long>(fps_tenths_ % 10));
      anchor_ms_ = actual_monotonic_ms;
      intervals_ = 0;
    }

    /// @brief The last measured rate.
    /// @return Frames per second times ten (600 is 60.0 fps); 0 until the first one-second window closes.
    uint32_t fps_tenths() const { return fps_tenths_; }

    /// @brief Forget all measurements, as at construction.
    void reset() { *this = FrameRateCounter{}; }

  private:
    friend void draw_fps(Surface &surface, const FrameRateCounter &counter, Point position);

    uint32_t anchor_ms_ = 0;
    uint32_t last_ms_ = 0;
    uint32_t intervals_ = 0;
    uint32_t fps_tenths_ = 0;
    bool started_ = false;
    char label_[32] = "Render FPS --.-";
  };

  /// @brief Draw a tiny white-on-shadow HUD without allocating or changing drawing state.
  /// The HUD uses the whole surface, independently of the game's clip and mask.
  /// Paletted surfaces use their lightest and darkest nontransparent colours.
  /// @param surface The surface to draw on.
  /// @param counter The counter whose last measurement is shown ("--.-" before the first).
  /// @param position Top-left of the label in surface pixels.
  inline void draw_fps(Surface &surface, const FrameRateCounter &counter, Point position) {
    const auto pen = surface.pen;
    const auto clip = surface.clip;
    const auto alpha = surface.alpha;
    auto *const mask = surface.mask;

    Pen foreground(255, 255, 255), shadow(0, 0, 0);
    if(surface.format == PixelFormat::P) {
      int lightest = -1, darkest = 766;
      for(int index = 0; index < 256; ++index) {
        if(index == surface.transparent_index)
          continue;
        const auto &colour = surface.palette[index];
        const int brightness = int(colour.r) + colour.g + colour.b;
        if(brightness > lightest) {
          lightest = brightness;
          foreground.a = static_cast<uint8_t>(index);
        }
        if(brightness < darkest) {
          darkest = brightness;
          shadow.a = static_cast<uint8_t>(index);
        }
      }
    }

    surface.clip = Rect(Point(0, 0), surface.bounds);
    surface.alpha = 255;
    surface.mask = nullptr;
    const std::string_view label(counter.label_);
    surface.pen = shadow;
    surface.text(label, minimal_font, position + Point(1, 1));
    surface.pen = foreground;
    surface.text(label, minimal_font, position);

    surface.pen = pen;
    surface.clip = clip;
    surface.alpha = alpha;
    surface.mask = mask;
  }

}
