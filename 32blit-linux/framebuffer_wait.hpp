#pragma once

#include <cstdint>

namespace blit_linux {
  // Borrows the backend's framebuffer descriptor; never opens or closes it.
  // On coarse-timer kernels, use a measured vblank only when it is expected
  // before the rounded-up timer wake. Precise timers and other drivers sleep.
  class FramebufferWait {
  public:
    void reset(int fd = -1) noexcept;
    void wait(uint64_t timeout_us) noexcept;

  private:
    int fd_ = -1;
    uint64_t quantum_ns_ = 0;
    uint64_t period_ns_ = 0;
    uint64_t last_vblank_ns_ = 0;
  };
}
