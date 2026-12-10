// sdk::InputActions on ports without keyboard or gamepad names (32blit, Pico, native Linux):
// there are no physical bindings, so every action reads its fallback button.
#include "input_actions.hpp"

namespace sdk {
  bool physical_code(InputDevice, std::string_view, uint16_t &) { return false; }

  const char *physical_name(InputDevice, uint16_t) { return nullptr; }

  std::vector<const char *> physical_names(InputDevice) { return {}; }

  bool InputActions::physical_down(Binding) { return false; }

  bool InputActions::load(const std::string &) { return false; }
}
