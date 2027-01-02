/**
 * \file input_evdev_test.cpp
 * \brief Unit tests for input_evdev.cpp: key events from a pipe standing in for `/dev/input/event*`.
 */
#include <gtest/gtest.h>

// compiled in here, so the tests can add a device without opening one
#include "input_evdev.cpp"

namespace {
  using blit::Button;

  class EvdevInput : public testing::Test {
  protected:
    void SetUp() override {
      ASSERT_EQ(pipe(ends), 0);
      ASSERT_EQ(fcntl(ends[0], F_SETFL, O_NONBLOCK), 0);
      // input_shutdown() closes the reading end
      blit_linux::devices.push_back({ends[0], "pipe"});
    }

    void TearDown() override {
      blit_linux::input_shutdown();
      close(ends[1]);
    }

    /** \brief Send one key event; `value` is 1 for press, 0 for release, 2 for auto-repeat. */
    void send(uint16_t code, int value) {
      input_event event{};
      event.type = EV_KEY;
      event.code = code;
      event.value = value;
      ASSERT_EQ(write(ends[1], &event, sizeof(event)), ssize_t(sizeof(event)));
    }

    int ends[2] = {-1, -1};
  };

  TEST_F(EvdevInput, StandardShoulderCodesAndKeysPressTheShoulderButtons) {
    const struct { uint16_t code; uint32_t button; } mappings[] = {
      {BTN_TL, Button::L}, {BTN_TR, Button::R}, {BTN_TL2, Button::L2}, {BTN_TR2, Button::R2},
      {KEY_G, Button::L}, {KEY_H, Button::R}, {KEY_B, Button::L2}, {KEY_N, Button::R2},
    };
    for(const auto &mapping : mappings) {
      send(mapping.code, 1);
      EXPECT_EQ(blit_linux::input_poll(), mapping.button) << "code " << mapping.code;
      send(mapping.code, 2);
      EXPECT_EQ(blit_linux::input_poll(), mapping.button) << "code " << mapping.code;
      send(mapping.code, 0);
      EXPECT_EQ(blit_linux::input_poll(), 0u) << "code " << mapping.code;
    }
  }

  TEST_F(EvdevInput, ShoulderButtonsHoldTogetherWithTheDpadAndFaceButtons) {
    const struct { uint16_t code; uint32_t button; } keys[] = {
      {BTN_DPAD_UP, Button::DPAD_UP}, {BTN_DPAD_RIGHT, Button::DPAD_RIGHT}, {BTN_SOUTH, Button::A}, {BTN_NORTH, Button::Y},
      {BTN_TL, Button::L}, {BTN_TR, Button::R}, {BTN_TL2, Button::L2}, {BTN_TR2, Button::R2},
    };
    uint32_t expected = 0;
    for(const int value : {1, 0}) {
      for(const auto &key : keys) {
        send(key.code, value);
        expected ^= key.button;
        EXPECT_EQ(blit_linux::input_poll(), expected) << "code " << key.code << " value " << value;
      }
    }
  }
}
