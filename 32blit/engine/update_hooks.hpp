#pragma once

#include <cstdint>

namespace blit {
  /// @brief How many update observers may be attached at once.
  constexpr uint8_t max_update_observers = 16;

  /// @brief Owner-thread callbacks around each fixed game update. Neither callback allocates.
  /// Both callbacks receive `context`, the start of the fixed interval in milliseconds and the step length.
  struct UpdateObserver {
    /// @brief Passed unchanged to both callbacks; the caller owns it.
    void *context = nullptr;
    /// @brief Called before the game's update for the interval; may be null.
    void (*before)(void *, uint32_t interval_start, uint32_t step_ms) = nullptr;
    /// @brief Called after the game's update for the interval; may be null.
    void (*after)(void *, uint32_t interval_start, uint32_t step_ms) = nullptr;
  };

  /// @brief Names one attached observer. It stops matching once removed, even if the slot is reused.
  struct UpdateObserverHandle {
    /// @brief Slot generation at attach time; 0 means "no observer".
    uint32_t generation = 0;
    /// @brief Index of the slot, below max_update_observers.
    uint8_t slot = 0;
    /// @brief Test whether the handle names an observer.
    /// @return false for an empty handle.
    explicit operator bool() const noexcept { return generation != 0; }
  };

  /// @brief Attach an observer to every later fixed update. Remove the handle before destroying its context.
  /// @param observer Callbacks and context; at least one callback must be set.
  /// @return The handle, or an empty handle when both callbacks are null or all slots are in use.
  UpdateObserverHandle add_update_observer(const UpdateObserver &observer) noexcept;
  /// @brief Detach an observer. Safe inside a callback: a removed observer is not called again.
  /// @param handle A handle from add_update_observer.
  /// @return false when the handle is empty or was already removed.
  bool remove_update_observer(UpdateObserverHandle handle) noexcept;

  /// @brief How far a render time is into the interval after the last completed update.
  /// @param render_time Milliseconds on the same clock as the update times.
  /// @return 0 to 1; 1 before any completed update or once a whole interval has passed.
  float fixed_update_alpha(uint32_t render_time) noexcept;

  namespace detail {
    /// @brief Engine hook: run every observer's `before` for one fixed update.
    /// @param interval_start Start of the interval in milliseconds.
    /// @param step_ms Interval length in milliseconds.
    void begin_fixed_update(uint32_t interval_start, uint32_t step_ms);
    /// @brief Engine hook: run `after` for the observers begin_fixed_update saw, then record the interval.
    /// @param interval_start Start of the interval in milliseconds.
    /// @param step_ms Interval length in milliseconds.
    void end_fixed_update(uint32_t interval_start, uint32_t step_ms);
    /// @brief Forget the last interval, so fixed_update_alpha returns 1 until the next update completes.
    void reset_fixed_update_clock() noexcept;
  }
}
