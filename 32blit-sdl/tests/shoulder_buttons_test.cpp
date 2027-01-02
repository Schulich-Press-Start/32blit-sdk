// Shoulder buttons and triggers on the desktop port: from Input's event handlers to the blit::buttons a game reads.
#include "SDL.h"
#include "../Input.hpp"
#include "../Multiplayer.hpp"
#include "../System.hpp"
#include "engine/api.hpp"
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

  class ShoulderButtons : public testing::Test {
  protected:
    void SetUp() override {
      blit::update = ::update;
      blit::render = ::render;
      // System::loop() also runs the rumble and the network link.
      blit_input = &input;
      blit_multiplayer = &multiplayer;
      ASSERT_EQ(SDL_Init(SDL_INIT_GAMECONTROLLER), 0) << SDL_GetError();
    }
    void TearDown() override { SDL_Quit(); }

    uint32_t held() {
      system.loop();
      return blit::buttons.state;
    }
    void key(SDL_Keycode code, bool down) {
      SDL_Keysym sym{};
      sym.sym = code;
      sym.scancode = SDL_GetScancodeFromKey(code);
      input.handle_keyboard(sym, down);
    }

    System system;
    Input input{&system, nullptr};
    Multiplayer multiplayer{Multiplayer::Mode::Auto, "localhost"};
  };

#if SDL_VERSION_ATLEAST(2, 0, 14)
  class ControllerShoulders : public ShoulderButtons {
  protected:
    void SetUp() override {
      ASSERT_NO_FATAL_FAILURE(ShoulderButtons::SetUp());
      for(auto &id : pads) {
        const int index = SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX,
                                                    SDL_CONTROLLER_BUTTON_MAX, 0);
        ASSERT_GE(index, 0) << SDL_GetError();
        id = SDL_JoystickGetDeviceInstanceID(index);
        input.handle_controller_added(index);
      }
    }
    void TearDown() override {
      for(const auto id : pads) input.handle_controller_removed(id);
      ShoulderButtons::TearDown();
    }

    SDL_JoystickID pads[2] = {-1, -1};
  };

  TEST_F(ControllerShoulders, ShouldersAndTriggersHoldTogetherWithTheDpadAndFaceButtons) {
    input.handle_controller_button(pads[0], SDL_CONTROLLER_BUTTON_DPAD_UP, true);
    input.handle_controller_button(pads[0], SDL_CONTROLLER_BUTTON_A, true);
    input.handle_controller_button(pads[0], SDL_CONTROLLER_BUTTON_LEFTSHOULDER, true);
    input.handle_controller_button(pads[0], SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true);
    input.handle_controller_motion(pads[0], SDL_CONTROLLER_AXIS_TRIGGERLEFT, 32767);
    input.handle_controller_motion(pads[0], SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
    const uint32_t others = Button::DPAD_UP | Button::A | Button::R | Button::R2;
    EXPECT_EQ(held(), others | Button::L | Button::L2);
    input.handle_controller_button(pads[0], SDL_CONTROLLER_BUTTON_LEFTSHOULDER, false);
    input.handle_controller_motion(pads[0], SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0);
    EXPECT_EQ(held(), others);
  }

  TEST_F(ControllerShoulders, ATriggerRestingAtItsThresholdDoesNotFlicker) {
    const auto pull = [&](int value) {
      input.handle_controller_motion(pads[0], SDL_CONTROLLER_AXIS_TRIGGERRIGHT, value);
      return held();
    };
    // The first jitter stays below the press point, the second crosses it and the third sits near the release point.
    for(const int value : {300, 8000, 8400, 16000, 16383}) EXPECT_EQ(pull(value), 0u) << value;
    for(const int value : {16384, 16200, 16500, 15900, 32767, 8192}) EXPECT_EQ(pull(value), uint32_t(Button::R2)) << value;
    for(const int value : {8191, 8300, 8100, 9000, 0}) EXPECT_EQ(pull(value), 0u) << value;
  }

  TEST_F(ControllerShoulders, AButtonStaysHeldByTheOtherControllerAndEndsWhenItIsUnplugged) {
    for(const auto id : pads) input.handle_controller_motion(id, SDL_CONTROLLER_AXIS_TRIGGERLEFT, 30000);
    input.handle_controller_motion(pads[0], SDL_CONTROLLER_AXIS_TRIGGERLEFT, 0);
    EXPECT_EQ(held(), uint32_t(Button::L2));
    input.handle_controller_button(pads[0], SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true);
    input.handle_controller_button(pads[1], SDL_CONTROLLER_BUTTON_LEFTSHOULDER, true);
    EXPECT_EQ(held(), Button::L | Button::R | Button::L2);
    input.handle_controller_removed(pads[1]);
    EXPECT_EQ(held(), uint32_t(Button::R));
  }
#endif

  TEST_F(ShoulderButtons, KeysPressTheShoulderButtonsNextToTheOtherKeys) {
    for(const auto code : {SDLK_UP, SDLK_z, SDLK_g, SDLK_h, SDLK_b, SDLK_n}) key(code, true);
    const uint32_t rest = Button::DPAD_UP | Button::A | Button::R | Button::L2 | Button::R2;
    EXPECT_EQ(held(), rest | Button::L);
    key(SDLK_g, false);
    EXPECT_EQ(held(), rest);
  }
}
