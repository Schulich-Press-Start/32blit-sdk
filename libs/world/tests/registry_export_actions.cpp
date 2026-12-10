// Declared actions linked into the test copy of the registry exporter (registry_export_test.cpp).
#include "input_bindings.hpp"

namespace {
  const sdk::InputActionInfo movement[] = {{"move_left", blit::Button::DPAD_LEFT}, {"jump", blit::Button::A}};
  SDK_INPUT_ACTIONS(movement);
  const sdk::InputActionInfo menus[] = {{"pause", blit::Button::MENU}, {"photo"}};
  SDK_INPUT_ACTIONS(menus);
}
