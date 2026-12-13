#pragma once
#include <cstdint>
#include "input.hpp"

#include "../graphics/surface.hpp"
#include "../types/vec2.hpp"
#include "../types/vec3.hpp"

namespace blit {
  /// @brief Button state for the current update: held buttons and the edges since the last update.
  /// Test bits with Button masks, for example `buttons.pressed & Button::A`.
  extern ButtonState &buttons;
  /// @brief Analog reading of the left expansion ("hack") header pin on 32blit hardware, from 0 to 1.
  extern float &hack_left;
  /// @brief Analog reading of the right expansion ("hack") header pin on 32blit hardware, from 0 to 1.
  extern float &hack_right;
  /// @brief Vibration motor strength, from 0 (off) to 1. Ports without a motor ignore it.
  extern float &vibration;
  /// @brief Analog stick position, each axis from -1 to 1.
  extern Vec2 &joystick;
  /// @brief Accelerometer reading. Ports without an accelerometer leave it at zero.
  extern Vec3 &tilt;
  /// @brief Colour of the RGB status LED on 32blit hardware.
  extern Pen &LED;
}