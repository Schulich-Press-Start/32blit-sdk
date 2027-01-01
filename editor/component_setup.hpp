#pragma once

#include "scene.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace editor {
  /// @brief What a placed component still needs before it does anything.
  struct ComponentNeed {
    /// What to do next, such as "Choose the skeleton file."
    std::string message;
    /// Component to add to the same entity; null when a field of the component itself is unset.
    const char *component = nullptr;
  };

  /// @brief Finds the first thing a component is missing: another component beside it, or a required field.
  ///
  /// A component is often added before the values it needs, so the editor accepts an unfinished one and shows this
  /// message instead of refusing the edits that would complete it.
  /// @param scene Scene being edited.
  /// @param object Index of the entity or prefab in the scene.
  /// @param component Name of a component on it, its own or inherited from its prefab.
  /// @return The first need, or nothing when the component is complete or is the game's own.
  std::optional<ComponentNeed> component_need(const sdk::SceneDocument &scene, uint32_t object, std::string_view component);
}
