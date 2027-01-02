#pragma once

#include "../types/point.hpp"
#include "../types/vec2.hpp"
#include "../types/vec3.hpp"
#include <cstdint>

namespace blit {
  /// @brief Button bit masks, combined in ButtonState and passed to pressed().
  ///
  /// Every device has the D-pad and the face buttons. The shoulder buttons depend on the device:
  ///
  /// | Button | Original 32blit, Pico boards | T113 handheld | Miyoo Mini Plus | Desktop and browser |
  /// | --- | --- | --- | --- | --- |
  /// | L, R | no | yes | yes (L1, R1) | keys G, H or a controller's shoulder buttons |
  /// | L2, R2 | no | no | yes | keys B, N or a controller's triggers |
  ///
  /// A button the device does not have is never pressed. Use L and R for important actions, treat L2 and R2 as a
  /// bonus, and give every action another button if the game should run on the original 32blit.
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
    JOYSTICK = 1024,
    /// Left shoulder button of the main pair.
    L = 2048,
    /// Right shoulder button of the main pair.
    R = 4096,
    /// Second right shoulder button, or right trigger: a bonus few devices have.
    R2 = 8192,
    /// Second left shoulder button, or left trigger: a bonus few devices have.
    L2 = 16384
  };

  /// @brief A Button and the name tools use for it.
  struct ButtonName {
    /// @brief Name written in registry.json and shown by the editor; the enumerator's own spelling.
    const char *name;
    /// @brief The single button this name stands for.
    Button button;
    /// @brief Short list of the handhelds that have the button, for tools to show; nullptr for the original
    /// 32blit's own buttons.
    const char *devices = nullptr;
  };

  /// @brief Every Button with its name, in the order tools list them.
  ///
  /// The one list of button names: action fallbacks in registry.json, the editor's Input panel and the SDK's
  /// name lookups (sdk::button_name(), sdk::button_from_name()) all read it, so a new Button needs only a new
  /// entry here.
  inline constexpr ButtonName button_names[] = {
    {"DPAD_LEFT", DPAD_LEFT}, {"DPAD_RIGHT", DPAD_RIGHT}, {"DPAD_UP", DPAD_UP}, {"DPAD_DOWN", DPAD_DOWN},
    {"A", A}, {"B", B}, {"X", X}, {"Y", Y}, {"MENU", MENU}, {"HOME", HOME}, {"JOYSTICK", JOYSTICK},
    {"L", L, "T113, Miyoo"}, {"R", R, "T113, Miyoo"}, {"L2", L2, "Miyoo"}, {"R2", R2, "Miyoo"}
  };

  /// @brief Held buttons plus the edges of the last update, as Button bit masks.
  struct ButtonState {
    /// @brief Replace the held buttons (used by ports). The edge masks are left unchanged.
    ButtonState &operator=(uint32_t v) {
      state = v;

      return *this;
    }

    /// @brief The held buttons, so `buttons & Button::A` tests a held button.
    operator uint32_t() const {
      return state;
    }

    /// @brief Buttons held now.
    uint32_t state;
    /// @brief Buttons that went down since the last update.
    uint32_t pressed;
    /// @brief Buttons that came up since the last update.
    uint32_t released;
  };

  /// @brief Pointer coordinates are SDK framebuffer pixels, never window pixels.
  /// Inactive pointers cancel interaction; pressed/released last one Update.
  /// HALs without a pointer leave this state inactive.
  struct PointerState {
    /// @brief Framebuffer pixel under the pointer; meaningful only while active.
    Vec2 position = Vec2(0.0f, 0.0f);
    /// @brief The pointer is over the framebuffer and the window has focus.
    bool active = false;
    /// @brief The primary button is held.
    bool down = false;
    /// @brief The button went down during the last update; true for one update only.
    bool pressed = false;
    /// @brief The button came up during the last update; true for one update only.
    bool released = false;
  };

  /// @brief The mouse or touch pointer for the current update, in framebuffer pixels.
  extern PointerState pointer;

  /// @brief Test whether buttons are held.
  /// @param button One or more Button masks.
  /// @return true when any of them is held.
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
