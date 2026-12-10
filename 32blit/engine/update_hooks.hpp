#pragma once

#include <cstdint>

namespace blit {
  /// @brief How many update observers may be attached at once.
  constexpr uint8_t max_update_observers = 16;

  /// Owner-thread callbacks around each fixed game update. Neither callback allocates.
  struct UpdateObserver {
    void *context = nullptr;
    void (*before)(void *, uint32_t interval_start, uint32_t step_ms) = nullptr;
    void (*after)(void *, uint32_t interval_start, uint32_t step_ms) = nullptr;
  };

  struct UpdateObserverHandle {
    uint32_t generation = 0;
    uint8_t slot = 0;
    explicit operator bool() const noexcept { return generation != 0; }
  };

  /// Up to max_update_observers observers. Remove the handle before destroying its context.
  UpdateObserverHandle add_update_observer(const UpdateObserver &observer) noexcept;
  bool remove_update_observer(UpdateObserverHandle handle) noexcept;

  /// Fraction of the next fixed interval; one before any completed update.
  float fixed_update_alpha(uint32_t render_time) noexcept;

  namespace detail {
    void begin_fixed_update(uint32_t interval_start, uint32_t step_ms);
    void end_fixed_update(uint32_t interval_start, uint32_t step_ms);
    void reset_fixed_update_clock() noexcept;
  }
}
