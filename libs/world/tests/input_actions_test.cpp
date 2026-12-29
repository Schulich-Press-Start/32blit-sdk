#include "input_actions.hpp"
#include "../../../32blit-sdl/ActionInput.hpp"
#include "engine/api.hpp"
#include "../../tests/support/api_stub.hpp"

#include <SDL_gamecontroller.h>
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>

namespace {
  blit::ActionInput snapshot;

  class NamedInput : public testing::Test {
  protected:
    void SetUp() override {
      snapshot = {};
      blit::buttons = 0;
      std::filesystem::remove(path);
    }
    void TearDown() override { std::filesystem::remove(path); }

    void write(const char *text) {
      std::ofstream file(path, std::ios::binary);
      file << text;
      file.close();
      ASSERT_TRUE(file);
    }

    const std::string path = "blit-input-actions-test.bindings";
    sdk::InputActions input;
  };
}

// This test links the mapping but does not start the SDL game loop, so it supplies
// the key/pad snapshot and the engine's API data itself.
namespace {
  void print_log_line(const char *line) { std::fputs(line, stderr); }
  const blit::APIConst test_api = [] {
    blit::APIConst value{};
    value.debug = print_log_line;
    return value;
  }();
}
namespace blit {
  const ActionInput &action_input() { return snapshot; }
}
BLIT_TEST_API(test_api)

TEST_F(NamedInput, CombinesKeyboardAndGamepadStateBeforeComputingEdges) {
  using Device = sdk::InputActions::Device;
  const auto jump = input.action("jump");
  const auto unmapped = input.action("do-nothing");
  EXPECT_EQ(input.action("jump"), jump);
  EXPECT_NE(input.action("Jump"), jump);
  ASSERT_TRUE(input.bind(jump, Device::Keyboard, "Space"));
  ASSERT_TRUE(input.bind(jump, Device::Keyboard, "Left Shift"));
  ASSERT_TRUE(input.bind(jump, Device::Gamepad, "a"));
  EXPECT_FALSE(input.bind(jump, Device::Keyboard, "not a scancode"));
  EXPECT_FALSE(input.bind(jump, Device::Gamepad, "not a button"));
  EXPECT_FALSE(input.bind({}, Device::Keyboard, "Space"));

  snapshot.keys[SDL_SCANCODE_SPACE] = true;
  input.update();
  EXPECT_TRUE(input.down(jump));
  EXPECT_TRUE(input.pressed(jump));
  EXPECT_FALSE(input.released(jump));
  EXPECT_FALSE(input.down(unmapped));
  EXPECT_FALSE(input.down({}));

  snapshot.keys[SDL_SCANCODE_LSHIFT] = true;
  snapshot.pad = uint32_t{1} << SDL_CONTROLLER_BUTTON_A;
  input.update();
  EXPECT_FALSE(input.pressed(jump));
  snapshot.keys.reset();
  input.update();
  EXPECT_TRUE(input.down(jump));
  EXPECT_FALSE(input.pressed(jump));
  EXPECT_FALSE(input.released(jump));

  snapshot.pad = 0;
  snapshot.keys[SDL_SCANCODE_LSHIFT] = true;
  input.update();
  EXPECT_TRUE(input.down(jump));
  EXPECT_FALSE(input.pressed(jump));
  EXPECT_FALSE(input.released(jump));

  snapshot.keys.reset();
  input.update();
  EXPECT_FALSE(input.down(jump));
  EXPECT_FALSE(input.pressed(jump));
  EXPECT_TRUE(input.released(jump));
  input.update();
  EXPECT_FALSE(input.released(jump));
}

TEST_F(NamedInput, WithoutBindingsAnActionFollowsItsFallbackButtonEdges) {
  const auto jump = input.action("jump", blit::Button::A);
  input.update();
  EXPECT_FALSE(input.down(jump));

  blit::buttons = blit::Button::A | blit::Button::B;
  input.update();
  EXPECT_TRUE(input.down(jump));
  EXPECT_TRUE(input.pressed(jump));
  input.update();
  EXPECT_TRUE(input.down(jump));
  EXPECT_FALSE(input.pressed(jump));

  blit::buttons = blit::Button::B;
  input.update();
  EXPECT_FALSE(input.down(jump));
  EXPECT_TRUE(input.released(jump));
}

TEST_F(NamedInput, ABindingFileReplacesTheFallbackOnlyForActionsItBinds) {
  const auto jump = input.action("jump", blit::Button::A);
  const auto menu = input.action("menu", blit::Button::MENU);
  ASSERT_NO_FATAL_FAILURE(write("jump keyboard Space\n"));
  ASSERT_TRUE(input.load(path));

  blit::buttons = blit::Button::A | blit::Button::MENU;
  input.update();
  EXPECT_FALSE(input.down(jump));
  EXPECT_TRUE(input.pressed(menu));

  snapshot.keys[SDL_SCANCODE_SPACE] = true;
  input.update();
  EXPECT_TRUE(input.pressed(jump));
}

TEST_F(NamedInput, FileFallbacksWinOverCodeFallbacksUntilAReloadDropsThem) {
  const auto jump = input.action("jump", blit::Button::A);
  ASSERT_NO_FATAL_FAILURE(write("jump fallback B\ndash fallback X\nmenu fallback MENU\nmenu keyboard Escape\n"));
  ASSERT_TRUE(input.load(path));
  // Named after the load without a code fallback: the file's fallback applies.
  const auto dash = input.action("dash");
  const auto menu = input.action("menu", blit::Button::HOME);

  blit::buttons = blit::Button::A | blit::Button::MENU | blit::Button::HOME;
  input.update();
  EXPECT_FALSE(input.down(jump));
  EXPECT_FALSE(input.down(menu)) << "a key row replaces every fallback";
  blit::buttons = blit::Button::B | blit::Button::X;
  input.update();
  EXPECT_TRUE(input.pressed(jump));
  EXPECT_TRUE(input.pressed(dash));
  snapshot.keys[SDL_SCANCODE_ESCAPE] = true;
  input.update();
  EXPECT_TRUE(input.pressed(menu));

  snapshot.keys.reset();
  ASSERT_NO_FATAL_FAILURE(write("dash fallback none\n"));
  ASSERT_TRUE(input.load(path));
  EXPECT_EQ(input.action("dash"), dash);
  blit::buttons = blit::Button::A | blit::Button::X | blit::Button::HOME;
  input.update();
  EXPECT_TRUE(input.down(jump)) << "back to the code fallback";
  EXPECT_FALSE(input.down(dash));
  EXPECT_TRUE(input.down(menu));

  ASSERT_NO_FATAL_FAILURE(write("jump fallback Y\njump fallback Y\n"));
  EXPECT_FALSE(input.load(path)) << "one fallback row per action";
  input.update();
  EXPECT_TRUE(input.down(jump));
}

TEST_F(NamedInput, ReplacesBindingsOnlyAfterReadingAWholeValidFile) {
  const auto jump = input.action("jump");
  ASSERT_TRUE(input.bind(jump, sdk::InputActions::Device::Keyboard, "Space"));
  EXPECT_FALSE(input.load(path));
  ASSERT_NO_FATAL_FAILURE(write("jump keyboard B\njump gamepad unknown_button\n"));
  EXPECT_FALSE(input.load(path));
  snapshot.keys[SDL_SCANCODE_B] = true;
  input.update();
  EXPECT_FALSE(input.down(jump));
  snapshot.keys[SDL_SCANCODE_SPACE] = true;
  input.update();
  EXPECT_TRUE(input.down(jump));

  ASSERT_NO_FATAL_FAILURE(write("\xef\xbb\xbf  # default bindings\r\n\r\nroll\tkeyboard Left Shift  \r\n"
                                "jump gamepad b\r\n"));
  ASSERT_TRUE(input.load(path));
  EXPECT_EQ(input.action("jump"), jump);
  const auto roll = input.action("roll");
  snapshot.keys[SDL_SCANCODE_LSHIFT] = true;
  input.update();
  EXPECT_TRUE(input.released(jump));
  EXPECT_TRUE(input.pressed(roll));
  snapshot.pad = uint32_t{1} << SDL_CONTROLLER_BUTTON_B;
  input.update();
  EXPECT_TRUE(input.pressed(jump));

  ASSERT_NO_FATAL_FAILURE(write("# no bindings\n"));
  ASSERT_TRUE(input.load(path));
  input.update();
  EXPECT_TRUE(input.released(jump));
  EXPECT_TRUE(input.released(roll));
}

// On the desktop, an action with keyboard or gamepad rows reads only those, so each example's
// move actions need gamepad rows for a controller's D-pad to move the player.
TEST_F(NamedInput, ExampleMoveActionsFollowTheControllerDpad) {
  const auto examples = std::filesystem::path(__FILE__).parent_path() / "../../../examples";
  const std::pair<const char *, SDL_GameControllerButton> moves[] = {
    {"move_left", SDL_CONTROLLER_BUTTON_DPAD_LEFT}, {"move_right", SDL_CONTROLLER_BUTTON_DPAD_RIGHT},
    {"move_up", SDL_CONTROLLER_BUTTON_DPAD_UP}, {"move_down", SDL_CONTROLLER_BUTTON_DPAD_DOWN}};
  for(const char *example : {"first-game", "garden-walk"}) {
    sdk::InputActions actions;
    for(const auto &move : moves) actions.action(move.first);
    ASSERT_TRUE(actions.load((examples / example / "assets" / "input.bindings").u8string())) << example;
    for(const auto &move : moves) {
      const auto action = actions.action(move.first);
      snapshot = {};
      actions.update();
      snapshot.pad = uint32_t{1} << move.second;
      actions.update();
      EXPECT_TRUE(actions.pressed(action)) << example << ": " << move.first;
    }
  }
}
