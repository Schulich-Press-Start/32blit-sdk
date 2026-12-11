/*! \file input.cpp
    \brief Input handlers
*/
#include "input.hpp"
#include "api.hpp"

namespace blit {

  PointerState pointer{};

  /* Documented in input.hpp.
   * Return pressed state of a button or buttons.
   *
   * \param button Bitmask for button(s) to read.
   * \return `true` for pressed, `false` for released.
   */
  bool pressed(uint32_t button) {
    return buttons.state & button;
  }

  bool button_held(Button button) {
    return (buttons.state & button) != 0;
  }

  bool button_just_pressed(Button button) {
    return (buttons.pressed & button) != 0;
  }

  Direction held_direction() {
    if(button_held(Button::DPAD_LEFT)) return Direction::left;
    if(button_held(Button::DPAD_RIGHT)) return Direction::right;
    if(button_held(Button::DPAD_UP)) return Direction::up;
    if(button_held(Button::DPAD_DOWN)) return Direction::down;
    return Direction::none;
  }

  static Point dpad_axes(uint32_t mask) {
    Point axes;
    if(mask & Button::DPAD_LEFT) axes.x -= 1;
    if(mask & Button::DPAD_RIGHT) axes.x += 1;
    if(mask & Button::DPAD_UP) axes.y -= 1;
    if(mask & Button::DPAD_DOWN) axes.y += 1;
    return axes;
  }

  Point held_dpad() {
    return dpad_axes(buttons.state);
  }

  Point pressed_dpad() {
    return dpad_axes(buttons.pressed);
  }

  int wrap_choice(int current, int delta, int count) {
    if(count <= 0) return 0;
    // Widen first so a large delta cannot overflow; C++ keeps the dividend's sign, so fold negatives back.
    const int64_t moved = (int64_t(current) + delta) % count;
    return int(moved < 0 ? moved + count : moved);
  }

}
