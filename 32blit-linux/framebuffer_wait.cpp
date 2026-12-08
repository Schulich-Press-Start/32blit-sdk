#include "framebuffer_wait.hpp"

#include <cerrno>
#include <ctime>
#include <linux/fb.h>
#include <sys/ioctl.h>

namespace blit_linux {
  namespace {
    uint64_t nanoseconds(const timespec &time) noexcept {
      return uint64_t(time.tv_sec) * 1000000000 + time.tv_nsec;
    }

    uint64_t monotonic_ns() noexcept {
      timespec time;
      clock_gettime(CLOCK_MONOTONIC, &time);
      return nanoseconds(time);
    }

    int wait_vblank(int fd) noexcept {
      uint32_t crtc = 0;
      return ioctl(fd, FBIO_WAITFORVSYNC, &crtc);
    }
  }

  void FramebufferWait::reset(int fd) noexcept {
    fd_ = fd;
    period_ns_ = 0;
    quantum_ns_ = 0;
    last_vblank_ns_ = 0;
    last_timer_wake_ns_ = 0;
    if(fd < 0) return;

    timespec resolution;
    if(clock_getres(CLOCK_MONOTONIC, &resolution) != 0) return;
    quantum_ns_ = nanoseconds(resolution);
    // Leave high-resolution kernels alone. Probe outside the game loop only
    // when the reported clock granularity is at least one millisecond.
    if(quantum_ns_ < 1000000 || wait_vblank(fd) != 0) return;
    const uint64_t first = monotonic_ns();
    if(wait_vblank(fd) != 0) return;
    last_vblank_ns_ = monotonic_ns();
    period_ns_ = last_vblank_ns_ - first;
  }

  void FramebufferWait::wait(uint64_t timeout_us) noexcept {
    if(!timeout_us) return;
    if(period_ns_) {
      const uint64_t now_ns = monotonic_ns();
      const uint64_t until_vblank = period_ns_ - (now_ns - last_vblank_ns_) % period_ns_;
      const uint64_t timeout_ns = timeout_us * 1000;
      // Coarse timers expire on a shared tick grid, not a full quantum from now.
      // Until a successful sleep supplies its phase, retain the old estimate.
      const uint64_t phase_ns = last_timer_wake_ns_ ? (now_ns - last_timer_wake_ns_) % quantum_ns_ : 0;
      const uint64_t timer_wake = ((phase_ns + timeout_ns + quantum_ns_ - 1) / quantum_ns_)
        * quantum_ns_ - phase_ns;
      // Blindly waiting for every vblank can miss a whole refresh when a late
      // frame finishes just after it. Keep the earlier timer wake in that case.
      if(until_vblank <= timer_wake) {
        if(wait_vblank(fd_) == 0) {
          last_vblank_ns_ = monotonic_ns();
          return;
        }
        if(errno == EINTR) return;
        period_ns_ = 0;
      }
    }

    const timespec timeout{time_t(timeout_us / 1000000), long(timeout_us % 1000000) * 1000};
    if(nanosleep(&timeout, nullptr) == 0 && period_ns_)
      last_timer_wake_ns_ = monotonic_ns();
  }
}
