// The first-person controls of examples/cold-circuit: both layouts and the switch, and the keys and gamepad
// buttons behind them, from Input's event handlers to what the game gets.
#include "SDL.h"
#include "../Input.hpp"
#include "../Multiplayer.hpp"
#include "../System.hpp"
#include "../../examples/cold-circuit/first_person_controls.hpp"
#include "engine/engine.hpp"

#include <gtest/gtest.h>

// The globals Main.cpp defines for a game.
System *blit_system = nullptr;
Input *blit_input = nullptr;
Multiplayer *blit_multiplayer = nullptr;
const char *launch_path = nullptr;

void init() {}
void update(uint32_t) {}
void render(uint32_t) {}

namespace {
  using blit::Button;
  using fps::Controls;
  using fps::Layout;
  using fps::Output;

  constexpr float dt = .01f;

  Output press(Controls &controls, uint32_t held, float step = dt) { return controls.update({held}, step); }
  Output press(Layout layout, uint32_t held, float step = dt) {
    Controls controls(layout);
    return press(controls, held, step);
  }

  void expect(const Output &out, float forward, float side, float turn, float look, bool fire) {
    EXPECT_NEAR(out.forward, forward, 1e-5f);
    EXPECT_NEAR(out.side, side, 1e-5f);
    EXPECT_NEAR(out.turn / dt, turn, .01f);
    EXPECT_NEAR(out.look / dt, look, .01f);
    EXPECT_EQ(out.fire, fire);
  }

  TEST(FirstPersonControls, FaceAimButtons) {
    const struct { uint32_t held; float forward, side, turn, look; bool fire; } cases[] = {
      {0, 0, 0, 0, 0, false},
      {Button::DPAD_UP, 1, 0, 0, 0, false}, {Button::DPAD_DOWN, -1, 0, 0, 0, false},
      {Button::DPAD_LEFT, 0, -1, 0, 0, false}, {Button::DPAD_RIGHT, 0, 1, 0, 0, false},
      {Button::Y, 0, 0, -125, 0, false}, {Button::A, 0, 0, 125, 0, false},
      {Button::X, 0, 0, 0, 72, false}, {Button::B, 0, 0, 0, -72, false},
      {Button::R, 0, 0, 0, 0, true}, {Button::R2, 0, 0, 0, 0, true},
      {Button::L | Button::MENU | Button::HOME | Button::JOYSTICK, 0, 0, 0, 0, false},
      {Button::A | Button::Y | Button::X | Button::B, 0, 0, 0, 0, false},
      // Diagonals are no faster, and walking, aiming and firing work together.
      {Button::DPAD_UP | Button::DPAD_RIGHT | Button::A | Button::X | Button::R, .70711f, .70711f, 88.388f, 50.912f, true},
    };
    for(const auto &c : cases) {
      SCOPED_TRACE(c.held);
      expect(press(Layout::FaceAim, c.held), c.forward, c.side, c.turn, c.look, c.fire);
    }
  }

  TEST(FirstPersonControls, ClassicButtons) {
    const struct { uint32_t held; float forward, side, turn, look; bool fire; } cases[] = {
      {Button::DPAD_UP, 1, 0, 0, 0, false}, {Button::DPAD_LEFT, 0, 0, -145, 0, false},
      {Button::DPAD_RIGHT, 0, 0, 145, 0, false}, {Button::B | Button::DPAD_RIGHT, 0, 1, 0, 0, false},
      {Button::X, 0, 0, 0, 95, false}, {Button::Y, 0, 0, 0, -95, false}, {Button::A, 0, 0, 0, 0, true},
      {Button::R | Button::R2 | Button::L, 0, 0, 0, 0, false},
      {Button::B | Button::DPAD_DOWN | Button::DPAD_LEFT, -.70711f, -.70711f, 0, 0, false},
    };
    for(const auto &c : cases) {
      SCOPED_TRACE(c.held);
      expect(press(Layout::Classic, c.held), c.forward, c.side, c.turn, c.look, c.fire);
    }
  }

  TEST(FirstPersonControls, TurnsTheSameAtEveryUpdateRate) {
    for(const auto layout : {Layout::FaceAim, Layout::Classic}) {
      Controls fast(layout), slow(layout);
      float turned[2] = {}, looked[2] = {};
      for(int i = 0; i < 100; ++i) {
        const auto out = press(fast, Button::DPAD_LEFT | Button::A | Button::X, .01f);
        turned[0] += out.turn;
        looked[0] += out.look;
      }
      for(int i = 0; i < 50; ++i) {
        const auto out = press(slow, Button::DPAD_LEFT | Button::A | Button::X, .02f);
        turned[1] += out.turn;
        looked[1] += out.look;
      }
      EXPECT_NEAR(turned[0], turned[1], .01f);
      EXPECT_NEAR(looked[0], looked[1], .01f);
    }
  }

  TEST(FirstPersonControls, TheStickWalksAndIgnoresSmallMoves) {
    for(const auto layout : {Layout::FaceAim, Layout::Classic}) {
      Controls controls(layout);
      expect(controls.update({0, .5f, -.25f}, dt), .25f, .5f, 0, 0, false);
      expect(controls.update({0, .1f, .1f}, dt), 0, 0, 0, 0, false);
      expect(controls.update({0, 1, -1}, dt), .70711f, .70711f, 0, 0, false);
    }
  }

  TEST(FirstPersonControls, L2ChangesTheLayoutOncePerPress) {
    Controls controls;
    EXPECT_TRUE(press(controls, Button::L2).layout_changed);
    EXPECT_EQ(controls.layout(), Layout::Classic);
    EXPECT_FALSE(press(controls, Button::L2).layout_changed);
    press(controls, 0);
    EXPECT_TRUE(press(controls, Button::L2).layout_changed);
    EXPECT_EQ(controls.layout(), Layout::FaceAim);
  }

  TEST(FirstPersonControls, AHeldButtonGetsNoNewRoleWhenTheLayoutChanges) {
    Controls controls;
    press(controls, Button::A | Button::DPAD_UP);
    // A aims right before and would fire after. Walking goes on.
    expect(press(controls, Button::A | Button::DPAD_UP | Button::L2), 1, 0, 0, 0, false);
    expect(press(controls, Button::A | Button::DPAD_UP), 1, 0, 0, 0, false);
    press(controls, 0);
    EXPECT_TRUE(press(controls, Button::A).fire);
    expect(press(controls, Button::A | Button::L2), 0, 0, 0, 0, false);
    press(controls, 0);
    expect(press(controls, Button::A), 0, 0, 125, 0, false);
  }

  class DesktopControls : public testing::Test {
  protected:
    void SetUp() override {
      blit::update = ::update;
      blit::render = ::render;
      // System::loop() also runs the rumble and the network link.
      blit_input = &input;
      blit_multiplayer = &multiplayer;
      ASSERT_EQ(SDL_Init(SDL_INIT_GAMECONTROLLER), 0) << SDL_GetError();
    }
    void TearDown() override {
      blit::pointer = {};
      SDL_Quit();
    }

    void key(SDL_Keycode code, bool down = true) {
      SDL_Keysym sym{};
      sym.sym = code;
      sym.scancode = SDL_GetScancodeFromName(SDL_GetKeyName(code)); // the key map needs a window
      input.handle_keyboard(sym, down);
    }
    Output game(Layout layout) {
      system.loop();
      Controls controls(layout);
      return controls.update(reader.read(layout), dt);
    }

    System system;
    Input input{&system, nullptr};
    Multiplayer multiplayer{Multiplayer::Mode::Auto, "localhost"};
    fps::InputReader reader;
  };

  TEST_F(DesktopControls, LettersWalkArrowsAimAndSpaceFires) {
    const struct { SDL_Keycode code; float forward, side, turn, look; bool fire; } cases[] = {
      {SDLK_w, 1, 0, 0, 0, false}, {SDLK_s, -1, 0, 0, 0, false}, {SDLK_a, 0, -1, 0, 0, false}, {SDLK_d, 0, 1, 0, 0, false},
      {SDLK_UP, 0, 0, 0, 72, false}, {SDLK_DOWN, 0, 0, 0, -72, false}, {SDLK_LEFT, 0, 0, -125, 0, false}, {SDLK_RIGHT, 0, 0, 125, 0, false},
      {SDLK_SPACE, 0, 0, 0, 0, true}, {SDLK_h, 0, 0, 0, 0, true}, {SDLK_n, 0, 0, 0, 0, true},
      // The SDK's own keys for the face buttons stay.
      {SDLK_c, 0, 0, 0, 72, false}, {SDLK_x, 0, 0, 0, -72, false}, {SDLK_v, 0, 0, -125, 0, false}, {SDLK_z, 0, 0, 125, 0, false},
    };
    for(const auto &c : cases) {
      SCOPED_TRACE(SDL_GetKeyName(c.code));
      key(c.code);
      expect(game(Layout::FaceAim), c.forward, c.side, c.turn, c.look, c.fire);
      key(c.code, false);
    }
    // The same direction on both hands: walk left and aim left.
    key(SDLK_a);
    key(SDLK_LEFT);
    expect(game(Layout::FaceAim), 0, -1, -125, 0, false);
  }

  TEST_F(DesktopControls, ClassicKeepsTheButtonsOfTheKeys) {
    key(SDLK_LEFT);
    expect(game(Layout::Classic), 0, 0, -145, 0, false);
    key(SDLK_x);
    expect(game(Layout::Classic), 0, -1, 0, 0, false);
    key(SDLK_z);
    EXPECT_TRUE(game(Layout::Classic).fire);
    key(SDLK_z, false);
    key(SDLK_SPACE);
    EXPECT_FALSE(game(Layout::Classic).fire);
  }

  TEST_F(DesktopControls, AMouseClickDoesNotWalk) {
    // Input moves the stick with a held left button.
    system.set_joystick(0, .8f);
    system.set_joystick(1, .8f);
    system.loop();
    blit::pointer.down = true;
    const auto clicked = reader.read(Layout::FaceAim);
    EXPECT_EQ(clicked.stick_x, 0);
    EXPECT_EQ(clicked.stick_y, 0);
    blit::pointer.down = false;
    EXPECT_FLOAT_EQ(reader.read(Layout::FaceAim).stick_x, .8f);
  }

#if SDL_VERSION_ATLEAST(2, 0, 14)
  TEST_F(DesktopControls, GamepadFaceButtonsAimByPosition) {
    const int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX,
                                                SDL_CONTROLLER_BUTTON_MAX, 0);
    ASSERT_GE(index, 0) << SDL_GetError();
    const auto pad = SDL_JoystickGetDeviceInstanceID(index);
    input.handle_controller_added(index);
    const struct { int button; float side, turn, look; bool aim_fire; bool classic_fire; } cases[] = {
      {SDL_CONTROLLER_BUTTON_Y, 0, 0, 72, false, false},     // top
      {SDL_CONTROLLER_BUTTON_A, 0, 0, -72, false, true},     // bottom
      {SDL_CONTROLLER_BUTTON_X, 0, -125, 0, false, false},   // left
      {SDL_CONTROLLER_BUTTON_B, 0, 125, 0, false, false},    // right
      {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, 0, 0, 0, true, false},
      {SDL_CONTROLLER_BUTTON_DPAD_LEFT, -1, 0, 0, false, false},
    };
    for(const auto &c : cases) {
      SCOPED_TRACE(SDL_GameControllerGetStringForButton(SDL_GameControllerButton(c.button)));
      input.handle_controller_button(pad, c.button, true);
      expect(game(Layout::FaceAim), 0, c.side, c.turn, c.look, c.aim_fire);
      EXPECT_EQ(game(Layout::Classic).fire, c.classic_fire);
      input.handle_controller_button(pad, c.button, false);
    }
    input.handle_controller_removed(pad);
  }
#endif
}
