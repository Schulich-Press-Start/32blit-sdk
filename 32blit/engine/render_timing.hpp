#pragma once

#include <cstdint>

namespace blit {
  /// @brief The highest render rate set_render_rate accepts, in frames per second.
  constexpr uint16_t max_render_rate = 240;

  /// @brief Choose how often the port renders.
  /// Rendering is independent of the engine's fixed 100 Hz updates. Ports may
  /// render less often when work or the display cannot sustain this target.
  /// @param fps Frames per second, from 1 to max_render_rate.
  /// @return false, leaving the rate unchanged, when fps is out of range.
  bool set_render_rate(uint16_t fps) noexcept;
  uint16_t render_rate() noexcept;

  namespace detail {
    /// Monotonic microsecond deadlines shared by native and browser ports.
    /// Fractional periods retain their phase while frames meet their deadlines.
    /// Missed frames are never queued; a missed slot rebases the next deadline
    /// against actual start/completion times without adding a whole slot of sleep.
    class RenderCadence {
    public:
      void configure(uint64_t now_us, uint16_t fps, uint64_t minimum_period_us = 0) noexcept;
      bool due(uint64_t now_us) const noexcept { return now_us >= deadline_us_; }
      void advance(uint64_t frame_start_us, uint64_t finished_us) noexcept;
      uint64_t next_deadline_us() const noexcept { return deadline_us_; }
      uint64_t period_us() const noexcept {
        return (period_numerator_ + period_denominator_ - 1) / period_denominator_;
      }

    private:
      void update_deadline() noexcept;

      uint64_t anchor_us_ = 0;
      uint64_t deadline_us_ = 0;
      uint64_t last_frame_us_ = 0;
      uint64_t slot_ = 0;
      uint64_t minimum_period_us_ = 0;
      uint64_t period_numerator_ = 1000000;
      uint16_t period_denominator_ = 60;
      uint16_t fps_ = 0;
      bool have_frame_ = false;
    };
  }
}
