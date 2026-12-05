#pragma once

#include <cstdint>

namespace blit::simulator {
  enum class FrameStatus : int { normal = 0, slow = 1, frozen = 2 };
  constexpr uint64_t frame_budget_us = 16600;
  constexpr uint64_t work_stall_us = 1000000;
  constexpr uint32_t render_interval_ms = 20;

  constexpr uint32_t advance_render_anchor(uint32_t previous, uint32_t now) {
    return previous + ((now - previous) / render_interval_ms) * render_interval_ms;
  }

  // Only elapsed time inside user callbacks and completed frame work count.
  // Queued wakeups, redraw/presentation waits and debugger polling do not.
  constexpr FrameStatus frame_status(uint64_t completed_frame_us, uint64_t active_work_us) {
    if(active_work_us >= work_stall_us) return FrameStatus::frozen;
    if(completed_frame_us > frame_budget_us || active_work_us > frame_budget_us)
      return FrameStatus::slow;
    return FrameStatus::normal;
  }
}
