#include "render_timing.hpp"

#include <atomic>

namespace blit {
  namespace {
    std::atomic<uint16_t> target_render_rate{60};
  }

  bool set_render_rate(uint16_t fps) noexcept {
    if(fps < 1 || fps > max_render_rate) return false;
    target_render_rate.store(fps, std::memory_order_relaxed);
    return true;
  }

  uint16_t render_rate() noexcept {
    return target_render_rate.load(std::memory_order_relaxed);
  }

  namespace detail {
    void RenderCadence::configure(uint64_t now_us, uint16_t fps, uint64_t minimum_period_us) noexcept {
      if(fps == fps_ && minimum_period_us == minimum_period_us_) return;

      const bool initialized = fps_ != 0;
      fps_ = fps;
      minimum_period_us_ = minimum_period_us;
      if(minimum_period_us > 1000000 / fps) {
        period_numerator_ = minimum_period_us;
        period_denominator_ = 1;
      } else {
        period_numerator_ = 1000000;
        period_denominator_ = fps;
      }
      anchor_us_ = initialized && have_frame_ ? last_frame_us_ : now_us;
      slot_ = initialized && have_frame_ ? 1 : 0;
      update_deadline();
    }

    void RenderCadence::update_deadline() noexcept {
      // Split the quotient before multiplying, so uptime does not overflow a
      // microseconds * fps calculation. Deadlines round up, never early.
      deadline_us_ = anchor_us_ + (slot_ / period_denominator_) * period_numerator_
        + ((slot_ % period_denominator_) * period_numerator_ + period_denominator_ - 1)
          / period_denominator_;
    }

    void RenderCadence::advance(uint64_t frame_start_us, uint64_t finished_us) noexcept {
      last_frame_us_ = frame_start_us;
      have_frame_ = true;
      const uint64_t elapsed = frame_start_us - anchor_us_;
      const uint64_t elapsed_slots = (elapsed / period_numerator_) * period_denominator_
        + ((elapsed % period_numerator_) * period_denominator_) / period_numerator_;
      slot_ = elapsed_slots + 1;
      update_deadline();
      if(deadline_us_ <= finished_us) {
        // A late start can miss the next slot even when rendering itself fits.
        // Rebase without adding a whole slot or rendering a catch-up burst.
        anchor_us_ = finished_us;
        const auto earliest_target_us = frame_start_us + period_us();
        if(anchor_us_ < earliest_target_us) anchor_us_ = earliest_target_us;
        slot_ = 0;
        update_deadline();
      }
      const auto earliest_frame_us = frame_start_us + minimum_period_us_;
      if(deadline_us_ < earliest_frame_us) deadline_us_ = earliest_frame_us;
    }
  }
}
