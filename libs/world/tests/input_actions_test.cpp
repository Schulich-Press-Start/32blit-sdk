#include "input_actions.hpp"
#include "../../../32blit-sdl/ActionInput.hpp"
#include "engine/api.hpp"
#include "engine/api_private.hpp"

#include <SDL_gamecontroller.h>
#include "../../../32blit-sdl/Renderer.hpp"
#include "../../../32blit-sdl/System.hpp"
#include "graphics/screen_fit.hpp"
#include <limits>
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
  blit::APIData test_api_data;
}
namespace blit {
  const ActionInput &action_input() { return snapshot; }
  const APIConst &api = test_api;
  APIData &api_data = test_api_data;
}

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

TEST(FramebufferPointer, MapsLoresPanelPixelsToFramebufferPixels) {
  const SDL_Rect active{0, 0, 160, 120};
  const SDL_Rect panel{0, 0, 320, 240};
  blit::Vec2 position;
  ASSERT_TRUE(Renderer::map_pointer(active, panel, 0, 0, position));
  EXPECT_FLOAT_EQ(position.x, 0);
  EXPECT_FLOAT_EQ(position.y, 0);
  ASSERT_TRUE(Renderer::map_pointer(active, panel, 161, 121, position));
  EXPECT_FLOAT_EQ(position.x, 80);
  EXPECT_FLOAT_EQ(position.y, 60);
  ASSERT_TRUE(Renderer::map_pointer(active, panel, 319, 239, position));
  EXPECT_FLOAT_EQ(position.x, 159);
  EXPECT_FLOAT_EQ(position.y, 119);
}

TEST(FramebufferPointer, UsesTheSameFitAsCustomAspectRendering) {
  const SDL_Rect active{0, 0, 96, 96};
  const auto fit = blit::fit_screen({480, 272}, {active.w, active.h});
  const SDL_Rect panel{fit.x, fit.y, active.w * fit.scale, active.h * fit.scale};
  blit::Vec2 position;
  ASSERT_TRUE(Renderer::map_pointer(active, panel, panel.x, panel.y, position));
  EXPECT_FLOAT_EQ(position.x, 0);
  EXPECT_FLOAT_EQ(position.y, 0);
  ASSERT_TRUE(Renderer::map_pointer(active, panel, panel.x + panel.w - 1,
                                    panel.y + panel.h - 1, position));
  EXPECT_FLOAT_EQ(position.x, 95);
  EXPECT_FLOAT_EQ(position.y, 95);
  EXPECT_FALSE(Renderer::map_pointer(active, panel, panel.x - 1, panel.y, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, panel.x, panel.y - 1, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, panel.x + panel.w, panel.y, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, panel.x, panel.y + panel.h, position));
}

TEST(FramebufferPointer, KeepsFractionalLetterboxCoordinatesOutside) {
  const SDL_Rect active{0, 0, 320, 240};
  const SDL_Rect panel{0, 0, 320, 240};
  blit::Vec2 position(17, 23);
  EXPECT_FALSE(Renderer::map_pointer(active, panel, -0.25f, 12, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, 12, -0.25f, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, 320, 12, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, 12, 240, position));
  EXPECT_FLOAT_EQ(position.x, 17);
  EXPECT_FLOAT_EQ(position.y, 23);
  ASSERT_TRUE(Renderer::map_pointer(active, panel, 319.75f, 239.75f, position));
  EXPECT_FLOAT_EQ(position.x, 319);
  EXPECT_FLOAT_EQ(position.y, 239);
}

TEST(FramebufferPointer, RejectsUnreadyOrInvalidMappingWithoutChangingPosition) {
  const SDL_Rect active{0, 0, 160, 120};
  const SDL_Rect panel{0, 0, 320, 240};
  blit::Vec2 position(17, 23);
  EXPECT_FALSE(Renderer::map_pointer({}, panel, 10, 10, position));
  EXPECT_FALSE(Renderer::map_pointer(active, {}, 10, 10, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, std::numeric_limits<float>::quiet_NaN(), 10, position));
  EXPECT_FALSE(Renderer::map_pointer(active, panel, 10, std::numeric_limits<float>::infinity(), position));
  EXPECT_FLOAT_EQ(position.x, 17);
  EXPECT_FLOAT_EQ(position.y, 23);
}

TEST(FramebufferPointer, FollowsChangedFramebufferDimensionsAndSourceOffsets) {
  blit::Vec2 position;
  const SDL_Rect panel{0, 0, 320, 240};
  ASSERT_TRUE(Renderer::map_pointer({0, 0, 160, 120}, panel, 160, 120, position));
  EXPECT_FLOAT_EQ(position.x, 80);
  EXPECT_FLOAT_EQ(position.y, 60);
  ASSERT_TRUE(Renderer::map_pointer({0, 0, 320, 240}, panel, 160, 120, position));
  EXPECT_FLOAT_EQ(position.x, 160);
  EXPECT_FLOAT_EQ(position.y, 120);
  ASSERT_TRUE(Renderer::map_pointer({8, 12, 160, 120}, panel, 160, 120, position));
  EXPECT_FLOAT_EQ(position.x, 88);
  EXPECT_FLOAT_EQ(position.y, 72);
}

TEST(FramebufferPointer, StartsInactiveAndHoverDoesNotCreateAnEdge) {
  PointerInput input;
  const auto initial = input.snapshot(true);
  EXPECT_FALSE(initial.active);
  EXPECT_FALSE(initial.down);
  EXPECT_FALSE(initial.pressed);
  EXPECT_FALSE(initial.released);
  input.set(blit::Vec2(12, 34), true, false);
  const auto hover = input.snapshot(true);
  EXPECT_TRUE(hover.active);
  EXPECT_FLOAT_EQ(hover.position.x, 12);
  EXPECT_FLOAT_EQ(hover.position.y, 34);
  EXPECT_FALSE(hover.down);
  EXPECT_FALSE(hover.pressed);
  EXPECT_FALSE(hover.released);
}

TEST(FramebufferPointer, ConsumesEdgesOnlyAtUpdateEvenAcrossRenderAndCatchup) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  for(int render = 0; render < 3; ++render) {
    const auto snapshot = input.snapshot(false);
    EXPECT_TRUE(snapshot.down);
    EXPECT_FALSE(snapshot.pressed);
    EXPECT_FALSE(snapshot.released);
  }
  const auto press = input.snapshot(true);
  EXPECT_TRUE(press.down);
  EXPECT_TRUE(press.pressed);
  EXPECT_FALSE(press.released);
  input.set(blit::Vec2(13, 35), true, true);
  const auto catchup = input.snapshot(true);
  EXPECT_TRUE(catchup.down);
  EXPECT_FALSE(catchup.pressed);
  EXPECT_FALSE(catchup.released);
  input.set(blit::Vec2(13, 35), true, false);
  EXPECT_TRUE(input.snapshot(true).released);
  EXPECT_FALSE(input.snapshot(true).released);
}

TEST(FramebufferPointer, RetainsACompleteClickBetweenUpdates) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  input.set(blit::Vec2(12, 34), true, false);
  const auto click = input.snapshot(true);
  EXPECT_TRUE(click.active);
  EXPECT_FALSE(click.down);
  EXPECT_TRUE(click.pressed);
  EXPECT_TRUE(click.released);
  const auto next = input.snapshot(true);
  EXPECT_FALSE(next.pressed);
  EXPECT_FALSE(next.released);
}

TEST(FramebufferPointer, OutsideOrFocusLossCancelsEvenWhenReenteredBeforeUpdate) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  ASSERT_TRUE(input.snapshot(true).pressed);
  input.set(blit::Vec2(), false, true);
  input.set(blit::Vec2(12, 34), true, true);
  const auto cancel = input.snapshot(true);
  EXPECT_FALSE(cancel.active);
  EXPECT_FALSE(cancel.down);
  EXPECT_FALSE(cancel.pressed);
  EXPECT_TRUE(cancel.released);
  const auto reentered = input.snapshot(true);
  EXPECT_TRUE(reentered.active);
  EXPECT_FALSE(reentered.down);
  EXPECT_FALSE(reentered.pressed);
  EXPECT_FALSE(reentered.released);
  input.set(blit::Vec2(12, 34), true, false);
  EXPECT_FALSE(input.snapshot(true).released);
  input.set(blit::Vec2(12, 34), true, true);
  EXPECT_TRUE(input.snapshot(true).pressed);
}

TEST(FramebufferPointer, CancelsAPendingPressRatherThanReportingAShortClick) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  input.set(blit::Vec2(), false, true);
  input.set(blit::Vec2(12, 34), true, false);
  const auto cancel = input.snapshot(true);
  EXPECT_FALSE(cancel.active);
  EXPECT_FALSE(cancel.down);
  EXPECT_FALSE(cancel.pressed);
  EXPECT_TRUE(cancel.released);
}

TEST(FramebufferPointer, FocusLossCancelsAReleasePendingForAnEarlierPress) {
  PointerInput input;
  input.set(blit::Vec2(12, 34), true, true);
  ASSERT_TRUE(input.snapshot(true).pressed);
  input.set(blit::Vec2(12, 34), true, false);
  input.set(blit::Vec2(), false, false);
  input.set(blit::Vec2(12, 34), true, false);
  const auto cancel = input.snapshot(true);
  EXPECT_FALSE(cancel.active);
  EXPECT_FALSE(cancel.down);
  EXPECT_FALSE(cancel.pressed);
  EXPECT_TRUE(cancel.released);
  EXPECT_TRUE(input.snapshot(true).active);
}
