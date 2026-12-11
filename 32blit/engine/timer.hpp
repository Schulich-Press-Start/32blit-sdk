#pragma once

#include <cstdint>
#include <vector>

namespace blit {

  /// @brief Calls a function every `duration` milliseconds, a set number of times or until stopped.
  ///
  /// The engine checks running timers before each batch of updates, using now(). A started timer registers
  /// itself with the engine and must stay at the same address until it is destroyed (keep it as a global or
  /// a member of a long-lived object). Destroying it unregisters it.
  struct Timer {
    /// @brief The function a timer calls; it receives the timer that fired.
    using TimerCallback = std::function<void (Timer &timer)>;

    /// @brief Called each time the timer fires.
    TimerCallback callback = nullptr;

    /// @brief Milliseconds between calls.
    uint32_t duration = 0;
    /// @brief now() when the current interval started.
    uint32_t started = 0;
    /// @brief now() when the timer was paused.
    uint32_t paused = 0;
    /// @brief How many times to fire before finishing; -1 repeats until stopped.
    int32_t loops = -1;
    /// @brief How many times the timer has fired since start() (not counted when `loops` is -1).
    int32_t loop_count = 0;
    /// @brief Values of Timer::state.
    enum state {
      UNINITIALISED,
      STOPPED,
      RUNNING,
      PAUSED,
      FINISHED
    };
    /// @brief The current state, one of the Timer::state values.
    uint8_t state = UNINITIALISED;

    void init(TimerCallback callback, uint32_t duration, int32_t loops = -1);
    void start();
    void pause();
    void stop();

    /// @brief Test whether the timer is counting.
    /// @return true between start() and stop(), pause() or the last loop.
    bool is_running()   { return this->state == RUNNING; }
    /// @brief Test whether the timer is paused.
    /// @return true after pause() until the next start().
    bool is_paused()    { return this->state == PAUSED; }
    /// @brief Test whether the timer was stopped.
    /// @return true after stop() until the next start().
    bool is_stopped()   { return this->state == STOPPED; }
    /// @brief Test whether the timer fired its last loop.
    /// @return true once `loops` calls have happened.
    bool is_finished()  { return this->state == FINISHED; }

    /// @brief An uninitialised timer. Call init() before start().
    Timer();
    /// @brief Construct and initialise a timer; it does not start until start() is called.
    /// @param callback Function to call each time the timer fires.
    /// @param duration Milliseconds between calls.
    /// @param loops How many times to fire; -1 repeats until stopped.
    Timer(TimerCallback callback, uint32_t duration, int32_t loops = -1);
    /// @brief Unregister the timer from the engine.
    ~Timer();
  };

  extern void update_timers(uint32_t time);
}
