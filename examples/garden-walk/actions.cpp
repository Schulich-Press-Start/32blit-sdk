// Each action and the 32blit button it reads until assets/input.bindings binds it.
// This file is built into the game and into the registry exporter, so registry.json
// lists the actions and the editor's Input panel shows their fallbacks.
#include "actions.hpp"

const sdk::InputActionInfo garden_actions[ActionCount] = {
  {"move_left", blit::Button::DPAD_LEFT},
  {"move_right", blit::Button::DPAD_RIGHT},
  {"move_up", blit::Button::DPAD_UP},
  {"move_down", blit::Button::DPAD_DOWN},
  {"route", blit::Button::A},
  {"menu", blit::Button::MENU},
  {"ui_accept", blit::Button::A},
  {"ui_back", blit::Button::B}
};
SDK_INPUT_ACTIONS(garden_actions);
