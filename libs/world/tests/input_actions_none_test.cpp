// InputActions as the device ports build it (input_bindings_none.cpp): binding files load, fallback rows apply,
// keyboard and gamepad rows are skipped, and actions read their fallback buttons.
// Built for native Linux (32blit-linux/tests) and on the desktop (32blit-sdl), which reads through blit::File.
#include "input_actions.hpp"
#include "engine/api.hpp"
#include "../../tests/support/api_stub.hpp"

#include <gtest/gtest.h>

#include <cstdio>
#include <string>

namespace {
  // The engine file API over stdio, for the blit::File reader of device firmware.
  blit::APIConst file_api() {
    auto api = test_support::make_api();
    api.open_file = [](const std::string &name, int) -> void * { return std::fopen(name.c_str(), "rb"); };
    api.read_file = [](void *file, uint32_t offset, uint32_t length, char *buffer) -> int32_t {
      if(std::fseek(static_cast<std::FILE *>(file), static_cast<long>(offset), SEEK_SET) != 0) return -1;
      return static_cast<int32_t>(std::fread(buffer, 1, length, static_cast<std::FILE *>(file)));
    };
    api.get_file_length = [](void *file) -> uint32_t {
      auto *stream = static_cast<std::FILE *>(file);
      std::fseek(stream, 0, SEEK_END);
      return static_cast<uint32_t>(std::ftell(stream));
    };
    api.close_file = [](void *file) -> int32_t { return std::fclose(static_cast<std::FILE *>(file)); };
    return api;
  }
  const blit::APIConst test_api = file_api();

  class InputActionsWithoutBindings : public testing::Test {
  protected:
    void SetUp() override {
      blit::buttons = 0;
      std::remove(path);
    }
    void TearDown() override { std::remove(path); }

    void write(const char *text) {
      std::FILE *file = std::fopen(path, "wb");
      ASSERT_NE(file, nullptr);
      std::fputs(text, file);
      ASSERT_EQ(std::fclose(file), 0);
    }
    bool down_with(sdk::InputActions::Handle action, uint32_t buttons) {
      blit::buttons = buttons;
      input.update();
      return input.down(action);
    }

    static constexpr const char *path = "blit-input-none-test.bindings";
    sdk::InputActions input;
  };
}
BLIT_TEST_API(test_api)

TEST_F(InputActionsWithoutBindings, ActionsFollowTheirFallbackButtons) {
  const auto jump = input.action("jump", blit::Button::A);
  EXPECT_FALSE(input.load(path));
  EXPECT_FALSE(input.bind(jump, sdk::InputActions::Device::Keyboard, "Space"));

  blit::buttons = blit::Button::A;
  input.update();
  EXPECT_TRUE(input.pressed(jump));
  input.update();
  EXPECT_TRUE(input.down(jump));
  EXPECT_FALSE(input.pressed(jump));
  blit::buttons = 0;
  input.update();
  EXPECT_TRUE(input.released(jump));
}

TEST_F(InputActionsWithoutBindings, FileFallbacksApplyOverCodeFallbacksAndKeyRowsAreSkipped) {
  const auto jump = input.action("jump", blit::Button::A);
  ASSERT_NO_FATAL_FAILURE(write("# remap\njump fallback B\njump keyboard Space\njump gamepad a\n"
                                "menu fallback MENU\nphoto fallback none\nroll keyboard Not A Key\n"));
  ASSERT_TRUE(input.load(path));
  EXPECT_FALSE(down_with(jump, blit::Button::A));
  EXPECT_TRUE(down_with(jump, blit::Button::B)) << "the file's fallback wins, and key rows do not replace it";
  // Actions named only in code after the load read the file's fallback.
  const auto menu = input.action("menu");
  EXPECT_TRUE(down_with(menu, blit::Button::MENU));
  input.action("jump", blit::Button::Y);
  EXPECT_FALSE(down_with(jump, blit::Button::Y));
  EXPECT_TRUE(down_with(jump, blit::Button::B)) << "a later code fallback does not override the file";
  EXPECT_FALSE(down_with(input.action("photo"), 0xffffffffu));

  // Reloading without the fallback row restores the latest code fallback; handles stay valid.
  ASSERT_NO_FATAL_FAILURE(write("menu fallback HOME\n"));
  ASSERT_TRUE(input.load(path));
  EXPECT_EQ(input.action("jump"), jump);
  EXPECT_TRUE(down_with(jump, blit::Button::Y));
  EXPECT_FALSE(down_with(menu, blit::Button::MENU));
  EXPECT_TRUE(down_with(menu, blit::Button::HOME));
}

TEST_F(InputActionsWithoutBindings, ShoulderFallbacksWorkTogetherWithTheDpadAndFaceButtons) {
  const auto aim = input.action("aim", blit::Button::L);
  ASSERT_NO_FATAL_FAILURE(write("walk fallback DPAD_UP\njump fallback A\nfire fallback R\nmap fallback L2\ndash fallback R2\n"));
  ASSERT_TRUE(input.load(path));
  const auto walk = input.action("walk"), jump = input.action("jump"), fire = input.action("fire"),
             map = input.action("map"), dash = input.action("dash");
  const uint32_t all = blit::Button::DPAD_UP | blit::Button::A | blit::Button::L | blit::Button::R | blit::Button::L2 | blit::Button::R2;
  blit::buttons = all;
  input.update();
  for(const auto action : {walk, jump, aim, fire, map, dash}) EXPECT_TRUE(input.pressed(action));
  // Releasing one shoulder button leaves the others and their neighbours held.
  blit::buttons = all & ~uint32_t(blit::Button::R);
  input.update();
  EXPECT_TRUE(input.released(fire));
  for(const auto action : {walk, jump, aim, map, dash}) EXPECT_TRUE(input.down(action));
}

TEST_F(InputActionsWithoutBindings, BadFilesChangeNothing) {
  const auto jump = input.action("jump", blit::Button::A);
  ASSERT_NO_FATAL_FAILURE(write("jump fallback B\n"));
  ASSERT_TRUE(input.load(path));
  for(const char *bad : {"jump fallback a\n", "jump fallback TRIGGER\n", "jump mouse Left\n", "jump fallback\n",
                         "jump fallback X\njump fallback Y\n", "jump fallback X\njump fallback X\n"}) {
    ASSERT_NO_FATAL_FAILURE(write(bad));
    EXPECT_FALSE(input.load(path)) << bad;
    EXPECT_TRUE(down_with(jump, blit::Button::B)) << bad;
  }
}
