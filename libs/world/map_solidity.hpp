#pragma once

#include <cstdint>

namespace sdk {
  /// @brief A map cell's authored solidity, relative to its tiles' "solid" property.
  enum class SolidOverride : uint8_t { Inherit, Walkable, Solid };
}
