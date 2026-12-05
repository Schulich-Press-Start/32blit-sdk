#pragma once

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
}
