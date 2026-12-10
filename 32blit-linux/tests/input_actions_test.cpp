// InputActions on a port without key bindings (input_bindings_none.cpp): actions
// read their fallback buttons and binding files are refused.
#include "input_actions.hpp"
#include "engine/api.hpp"
#include "engine/api_private.hpp"

#include <gtest/gtest.h>

namespace {
  const blit::APIConst test_api{};
  blit::APIData test_api_data;
}
namespace blit {
  const APIConst &api = test_api;
  APIData &api_data = test_api_data;
}

TEST(InputActionsWithoutBindings, ActionsFollowTheirFallbackButtons) {
  blit::buttons = 0;
  sdk::InputActions input;
  const auto jump = input.action("jump", blit::Button::A);
  EXPECT_FALSE(input.load("input.bindings"));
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
