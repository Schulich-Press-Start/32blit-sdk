#include <gtest/gtest.h>
#include "api_private.hpp"
#include "input.hpp"

namespace {
  void set_buttons(uint32_t held, uint32_t pressed) {
    blit::api_data.buttons.state = held;
    blit::api_data.buttons.pressed = pressed;
  }
}

TEST(Input, HeldDirectionLetsLeftAndRightWinADiagonal) {
  set_buttons(blit::Button::DPAD_LEFT | blit::Button::DPAD_UP, 0);
  EXPECT_EQ(blit::held_direction(), blit::Direction::left);
  set_buttons(blit::Button::DPAD_DOWN | blit::Button::DPAD_RIGHT, 0);
  EXPECT_EQ(blit::held_direction(), blit::Direction::right);
  set_buttons(blit::Button::A, blit::Button::DPAD_UP);
  EXPECT_EQ(blit::held_direction(), blit::Direction::none);
}

TEST(Input, DpadAxesCancelOppositeButtonsAndSeparateHeldFromPressed) {
  set_buttons(blit::Button::DPAD_UP | blit::Button::DPAD_DOWN | blit::Button::DPAD_RIGHT, blit::Button::DPAD_LEFT);
  EXPECT_EQ(blit::held_dpad(), blit::Point(1, 0));
  EXPECT_EQ(blit::pressed_dpad(), blit::Point(-1, 0));
  EXPECT_TRUE(blit::button_held(blit::Button::DPAD_UP));
  EXPECT_FALSE(blit::button_just_pressed(blit::Button::DPAD_UP));
  set_buttons(0, 0);
}

TEST(Input, WrapChoiceWrapsBothEndsAndToleratesAnEmptyList) {
  EXPECT_EQ(blit::wrap_choice(0, -1, 4), 3);
  EXPECT_EQ(blit::wrap_choice(3, 1, 4), 0);
  EXPECT_EQ(blit::wrap_choice(1, -9, 4), 0);
  EXPECT_EQ(blit::wrap_choice(2, 1, 0), 0);
}
