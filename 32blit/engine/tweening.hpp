#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace blit {
  /// @brief Unused flag kept for source compatibility. Pass a tween function such as tween_linear instead.
  const uint32_t LINEAR = 1UL << 0;

  /// @brief Animates `value` from `from` to `to` over `duration` milliseconds using an easing function.
  ///
  /// The engine recomputes `value` for every running tween before each batch of updates, using now().
  /// A started tween registers itself with the engine and must stay at the same address until it is
  /// destroyed (keep it as a global or a member of a long-lived object). Destroying it unregisters it.
  struct Tween {
    /// @brief An easing function: `t` milliseconds into a `d` millisecond tween from `b` to `c`.
    using TweenFunction = std::function<float(uint32_t t, float b, float c, uint32_t d)>;
    /// @brief The easing function, for example tween_linear.
    TweenFunction function = nullptr;

    /// @brief Value at the start of each loop.
    float from = 0.0f;
    /// @brief Value at the end of each loop.
    float to = 1.0f;
    /// @brief The current value. Read it in update() or render().
    float value = 0.0f;

    /// @brief Length of one loop in milliseconds.
    uint32_t duration = 0;
    /// @brief How many loops to run before finishing; -1 repeats until stopped.
    int32_t loops = -1;
    /// @brief Loops completed since start().
    int32_t loop_count = 0;
    /// @brief now() when the current loop started.
    uint32_t started = 0;
    /// @brief now() when the tween was paused.
    uint32_t paused = 0;

    /// @brief Values of Tween::state.
    enum state {
      UNINITIALISED,
      STOPPED,
      RUNNING,
      PAUSED,
      FINISHED
    };
    /// @brief The current state, one of the Tween::state values.
    uint8_t state = UNINITIALISED;

    void init(TweenFunction function, float start, float end, uint32_t duration, int32_t loops = -1);
    void start();
    void pause();
    void stop();

    /// @brief Test whether the tween is animating.
    /// @return true between start() and stop(), pause() or the last loop.
    bool is_running()   { return this->state == RUNNING; }
    /// @brief Test whether the tween is paused.
    /// @return true after pause() until the next start().
    bool is_paused()    { return this->state == PAUSED; }
    /// @brief Test whether the tween was stopped.
    /// @return true after stop() until the next start().
    bool is_stopped()   { return this->state == STOPPED; }
    /// @brief Test whether the tween completed its last loop.
    /// @return true once `loops` loops have run.
    bool is_finished()  { return this->state == FINISHED; }

    /// @brief An uninitialised tween. Call init() before start().
    Tween();
    /// @brief Construct and initialise a tween; it does not start until start() is called.
    /// @param function Easing function, for example tween_linear.
    /// @param start Value at the start of each loop.
    /// @param end Value at the end of each loop.
    /// @param duration Length of one loop in milliseconds.
    /// @param loops How many loops to run; -1 repeats until stopped.
    Tween(TweenFunction function, float start, float end, uint32_t duration, int32_t loops = -1);
    /// @brief Unregister the tween from the engine.
    ~Tween();
  };

  /// @brief Every started tween; the engine updates them. Do not change this list directly.
  extern std::vector<Tween *> tweens;

  void update_tweens(uint32_t time);

  /// @brief Swing along a cosine curve once per loop: starts at `c`, reaches `b` halfway, and returns to `c`.
  /// @param t Milliseconds since the loop started.
  /// @param b The value reached halfway through the loop (Tween::from).
  /// @param c The value at the start and end of the loop (Tween::to).
  /// @param d Loop length in milliseconds.
  /// @return The value at time `t`.
  float tween_sine(uint32_t t, float b, float c, uint32_t d);
  /// @brief Move from `b` to `c` at a constant rate.
  /// @param t Milliseconds since the loop started.
  /// @param b Start value.
  /// @param c End value.
  /// @param d Loop length in milliseconds.
  /// @return The value at time `t`.
  float tween_linear(uint32_t t, float b, float c, uint32_t d);
  /// @brief Quadratic curve that starts slowly and speeds up towards `c` (an ease-in).
  /// @param t Milliseconds since the loop started.
  /// @param b Start value.
  /// @param c End value.
  /// @param d Loop length in milliseconds.
  /// @return The value at time `t`.
  float tween_ease_in_quad(uint32_t t, float b, float c, uint32_t d);
  /// @brief Quadratic curve that starts fast and slows down towards `c` (an ease-out).
  /// @param t Milliseconds since the loop started.
  /// @param b Start value.
  /// @param c End value.
  /// @param d Loop length in milliseconds.
  /// @return The value at time `t`.
  float tween_ease_out_quad(uint32_t t, float b, float c, uint32_t d);
  /// @brief Quadratic curve that speeds up for the first half and slows down for the second.
  /// @param t Milliseconds since the loop started.
  /// @param b Start value.
  /// @param c End value.
  /// @param d Loop length in milliseconds.
  /// @return The value at time `t`.
  float tween_ease_in_out_quad(uint32_t t, float b, float c, uint32_t d);
}
