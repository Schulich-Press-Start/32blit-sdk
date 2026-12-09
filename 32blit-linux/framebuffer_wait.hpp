#pragma once

#include <cstdint>

namespace blit_linux {
  /// Borrows the backend's framebuffer descriptor; never opens or closes it.
  /// On coarse-timer kernels, predict the earlier vblank or timer wake, learning
  /// the timer phase from successful sleeps. Precise timers and other drivers sleep.
  class FramebufferWait {
  public:
    void reset(int fd = -1) noexcept;
    void wait(uint64_t timeout_us) noexcept;

  private:
    int fd_ = -1;
    uint64_t quantum_ns_ = 0;
    uint64_t period_ns_ = 0;
    uint64_t last_vblank_ns_ = 0;
    uint64_t last_timer_wake_ns_ = 0;
  };
}
