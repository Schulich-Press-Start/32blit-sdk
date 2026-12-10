// The garden's named actions. actions.cpp gives each one its name and fallback button, in this order.
#pragma once

#include "input_bindings.hpp"

enum Action { Left, Right, Up, Down, Route, Pause, Accept, Back, ActionCount };

extern const sdk::InputActionInfo garden_actions[ActionCount];
