#pragma once

#include "engine/api.hpp"
#include "engine/input.hpp"
#include "input_actions.hpp"

#include <cmath>
#include <cstdint>

// First-person controls with two button layouts. Held buttons go in; moves and turns come out.
//
//   FaceAim  The D-pad walks and sidesteps, X B Y A look up, down, left and right, R or R2 fires.
//   Classic  The D-pad walks and turns, or sidesteps while B is held. X and Y look up and down, A fires.
//
// L2 changes the layout. A device without L2 keeps the one the game starts with.
namespace fps {
  enum class Layout { FaceAim, Classic };

  struct Input {
    uint32_t held = 0;              // blit::Button bits
    float stick_x = 0, stick_y = 0; // right and down are positive
  };

  struct Output {
    float forward = 0, side = 0;    // -1 to 1, together never longer than 1; right is positive
    float turn = 0, look = 0;       // degrees to add in this update; right and up are positive
    bool fire = false;              // held
    bool layout_changed = false;    // true for one update
  };

  class Controls {
  public:
    explicit Controls(Layout layout = Layout::FaceAim) : layout_(layout) {}

    Layout layout() const { return layout_; }

    // Call once per game update.
    Output update(const Input &input, float dt) {
      using B = blit::Button;
      Output out;
      blocked_ &= input.held;
      if (input.held & ~previous_ & B::L2) {
        layout_ = layout_ == Layout::FaceAim ? Layout::Classic : Layout::FaceAim;
        out.layout_changed = true;
        // A button held during the change does nothing in its new role until it is pressed again.
        blocked_ |= input.held & (B::A | B::B | B::X | B::Y | B::R | B::R2);
      }
      previous_ = input.held;

      const uint32_t held = input.held & ~blocked_;
      const auto axis = [held](B minus, B plus) { return int((held & plus) != 0) - int((held & minus) != 0); };
      const int pad_x = axis(B::DPAD_LEFT, B::DPAD_RIGHT);
      out.forward = float(axis(B::DPAD_DOWN, B::DPAD_UP));
      if (layout_ == Layout::Classic) {
        const bool sidestep = (held & B::B) != 0;
        out.side = sidestep ? float(pad_x) : 0.f;
        out.turn = sidestep ? 0.f : float(pad_x) * classic_turn_speed * dt;
        out.look = float(axis(B::Y, B::X)) * classic_look_speed * dt;
        out.fire = (held & B::A) != 0;
      } else {
        const int turn = axis(B::Y, B::A), look = axis(B::B, B::X);
        // Aiming diagonally is no faster than in one direction.
        const float time = turn && look ? dt * .70710678f : dt;
        out.side = float(pad_x);
        out.turn = float(turn) * aim_turn_speed * time;
        out.look = float(look) * aim_look_speed * time;
        out.fire = (held & (B::R | B::R2)) != 0;
      }

      if (std::abs(input.stick_y) > stick_dead_zone) out.forward = -input.stick_y;
      if (std::abs(input.stick_x) > stick_dead_zone) out.side = input.stick_x;
      const float length = std::hypot(out.forward, out.side);
      if (length > 1) {
        out.forward /= length;
        out.side /= length;
      }
      return out;
    }

  private:
    // Degrees per second. Buttons aim at one constant speed: it is easier to predict than a slow start.
    static constexpr float aim_turn_speed = 125, aim_look_speed = 72;
    static constexpr float classic_turn_speed = 145, classic_look_speed = 95;
    static constexpr float stick_dead_zone = .16f;

    Layout layout_;
    uint32_t previous_ = 0, blocked_ = 0;
  };

  // Keys and gamepad buttons held on a desktop, which FaceAim uses differently from the SDK's button mapping.
  struct DesktopKeys {
    uint32_t arrows = 0;  // arrow keys, as D-pad bits
    uint32_t letters = 0; // W A S D, as D-pad bits
    uint32_t pad = 0;     // gamepad face buttons, as blit::Button bits
    uint32_t space = 0;   // not 0 while held
  };

  // Makes FaceAim comfortable on a desktop: W A S D walk, the arrow keys aim and Space fires. A gamepad's face
  // buttons aim by their position, because its A is at the bottom and its X on the left.
  inline uint32_t face_aim_buttons(uint32_t held, const DesktopKeys &keys) {
    using B = blit::Button;
    const auto move = [](uint32_t from, B button, B to) { return from & button ? uint32_t(to) : 0u; };
    held &= ~(keys.arrows & ~keys.letters) & ~keys.pad;
    held |= move(keys.arrows, B::DPAD_UP, B::X) | move(keys.arrows, B::DPAD_DOWN, B::B) |
            move(keys.arrows, B::DPAD_LEFT, B::Y) | move(keys.arrows, B::DPAD_RIGHT, B::A);
    held |= move(keys.pad, B::Y, B::X) | move(keys.pad, B::A, B::B) |
            move(keys.pad, B::X, B::Y) | move(keys.pad, B::B, B::A);
    return keys.space ? held | B::R : held;
  }

  // Reads the buttons, and on a desktop the keys above. Create it once; read() once per game update.
  class InputReader {
  public:
    InputReader() {
      for (unsigned i = 0; i < key_count; ++i) {
        handles_[i] = actions_.action(key_list[i].name);
        desktop_ = actions_.bind(handles_[i], key_list[i].device, key_list[i].name);
        if (!desktop_) return; // a handheld: blit::buttons says it all
      }
    }

    Input read(Layout layout) {
      Input input{blit::buttons.state};
      // On a desktop a mouse click also moves the stick. Here it only fires.
      if (!blit::pointer.down) {
        input.stick_x = blit::joystick.x;
        input.stick_y = blit::joystick.y;
      }
      if (desktop_ && layout == Layout::FaceAim) {
        DesktopKeys keys;
        actions_.update();
        for (unsigned i = 0; i < key_count; ++i)
          if (actions_.down(handles_[i])) keys.*key_list[i].group |= key_list[i].button;
        input.held = face_aim_buttons(input.held, keys);
      }
      return input;
    }

  private:
    struct Key {
      sdk::InputDevice device;
      const char *name;
      uint32_t DesktopKeys::*group;
      uint32_t button;
    };
    static constexpr Key key_list[] = {
      {sdk::InputDevice::Keyboard, "Up", &DesktopKeys::arrows, blit::Button::DPAD_UP},
      {sdk::InputDevice::Keyboard, "Down", &DesktopKeys::arrows, blit::Button::DPAD_DOWN},
      {sdk::InputDevice::Keyboard, "Left", &DesktopKeys::arrows, blit::Button::DPAD_LEFT},
      {sdk::InputDevice::Keyboard, "Right", &DesktopKeys::arrows, blit::Button::DPAD_RIGHT},
      {sdk::InputDevice::Keyboard, "W", &DesktopKeys::letters, blit::Button::DPAD_UP},
      {sdk::InputDevice::Keyboard, "S", &DesktopKeys::letters, blit::Button::DPAD_DOWN},
      {sdk::InputDevice::Keyboard, "A", &DesktopKeys::letters, blit::Button::DPAD_LEFT},
      {sdk::InputDevice::Keyboard, "D", &DesktopKeys::letters, blit::Button::DPAD_RIGHT},
      {sdk::InputDevice::Gamepad, "a", &DesktopKeys::pad, blit::Button::A},
      {sdk::InputDevice::Gamepad, "b", &DesktopKeys::pad, blit::Button::B},
      {sdk::InputDevice::Gamepad, "x", &DesktopKeys::pad, blit::Button::X},
      {sdk::InputDevice::Gamepad, "y", &DesktopKeys::pad, blit::Button::Y},
      {sdk::InputDevice::Keyboard, "Space", &DesktopKeys::space, 1},
    };
    static constexpr unsigned key_count = sizeof(key_list) / sizeof(key_list[0]);

    sdk::InputActions actions_;
    sdk::InputActions::Handle handles_[key_count];
    bool desktop_ = false;
  };
}
