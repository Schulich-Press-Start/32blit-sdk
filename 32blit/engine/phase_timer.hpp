#pragma once

#include <cstdint>

namespace blit {
  /// @brief Measures game time since the last start(), with no callbacks or registry.
  ///
  /// Pass now() (or the update's time) to every call. Unsigned subtraction keeps elapsed()
  /// correct when the millisecond clock wraps, for phases shorter than about 49 days.
  struct PhaseTimer {
    /// @brief Time of the last start(), in milliseconds.
    uint32_t started = 0;

    /// @brief Begin timing a new phase.
    /// @param now The current time in milliseconds.
    void start(uint32_t now) { started = now; }

    /// @brief Time spent in the current phase.
    /// @param now The current time in milliseconds.
    /// @return Milliseconds since the last start().
    uint32_t elapsed(uint32_t now) const { return now - started; }

    /// @brief Test whether the current phase has lasted at least `ms`.
    /// @param ms The phase length in milliseconds.
    /// @param now The current time in milliseconds.
    /// @return true once `ms` milliseconds have passed since the last start().
    bool after(uint32_t ms, uint32_t now) const { return elapsed(now) >= ms; }
  };
}
