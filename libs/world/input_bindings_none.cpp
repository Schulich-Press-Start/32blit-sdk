// sdk::InputActions on ports without keyboard or gamepad names (32blit, Pico, native Linux):
// there are no physical bindings, so every action reads its fallback button.
#include "input_actions.hpp"

namespace sdk {
  bool InputActions::parse_physical(Device, const char *, uint16_t &) { return false; }

  bool InputActions::physical_down(Binding) { return false; }

  bool InputActions::load(const std::string &) { return false; }
}
