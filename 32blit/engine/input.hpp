#pragma once

#include "../types/point.hpp"
#include "../types/vec2.hpp"
#include "../types/vec3.hpp"
#include <cstdint>

namespace blit {
  enum Button : unsigned int {
    DPAD_LEFT = 1,
    DPAD_RIGHT = 2,
    DPAD_UP = 4,
    DPAD_DOWN = 8,
    A = 16,
    B = 32,
    X = 64,
    Y = 128,
    MENU = 256,
    HOME = 512,
    JOYSTICK = 1024
  };

  struct ButtonState {
    ButtonState &operator=(uint32_t v) {
      state = v;

      return *this;
    }

    operator uint32_t() const {
      return state;
    }

    uint32_t state;
    uint32_t pressed, released; // state change since last update
  };

  /** Pointer coordinates are SDK framebuffer pixels, never window pixels.
   * Inactive pointers cancel interaction; pressed/released last one Update.
   * HALs without a pointer leave this state inactive.
   */
  struct PointerState {
    Vec2 position{};
    bool active = false;
    bool down = false;
    bool pressed = false;
    bool released = false;
  };

  extern PointerState pointer;

  extern bool pressed(uint32_t button);

  /// @brief One D-pad direction, used for movement and facing.
  enum class Direction : uint8_t {
    none, left, right, up, down
  };

  /// @brief Test whether a button is held down during this update.
  /// @param button The button to test.
  /// @return true while the button is down.
  bool button_held(Button button);

  /// @brief Test whether a button went down since the previous update.
  /// @param button The button to test.
  /// @return true only in the update where the button was pressed.
  bool button_just_pressed(Button button);

  /// @brief Read the held D-pad as one direction. Left and right win a diagonal.
  /// @return The held direction, or Direction::none when no D-pad button is held.
  Direction held_direction();

  /// @brief Read the held D-pad as an axis pair.
  /// @return -1, 0 or +1 on each axis; opposite buttons cancel. Right and down are positive.
  Point held_dpad();

  /// @brief Read the D-pad buttons pressed during this update as an axis pair.
  /// @return -1, 0 or +1 on each axis; opposite buttons cancel. Right and down are positive.
  Point pressed_dpad();

  /// @brief Move a list cursor, wrapping around both ends.
  /// @param current The current choice, from 0 to count - 1.
  /// @param delta How far to move; negative moves backwards.
  /// @param count How many choices the list has.
  /// @return The new choice in [0, count), or 0 when count is not positive.
  int wrap_choice(int current, int delta, int count);
}
