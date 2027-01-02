#pragma once

#include "scene.hpp"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  /// @brief Reports whether a scene needs a game built with 3D, because one of its entities or prefabs has one of the
  /// SDK's 3D components.
  /// @param scene Scene being edited.
  /// @return True when a 2D game cannot load it.
  bool uses_three_d(const sdk::SceneDocument &scene);

  /// @brief uses_three_d() for the saved scene files of a project.
  /// @param root Project root.
  /// @param scenes Project-relative .scene files.
  /// @return True when one of them needs 3D.
  bool uses_three_d(const std::filesystem::path &root, const std::vector<std::string> &scenes);
  /// @brief What a placed component still needs before it does anything.
  struct ComponentNeed {
    /// What to do next, such as "Choose the skeleton file."
    std::string message;
    /// Component to add to the same entity; null when a field of the component itself is unset.
    const char *component = nullptr;
  };

  /// @brief A field's value as the scene sets it: the object's own, else its prefab's.
  /// @param scene Scene being edited.
  /// @param object Entity or prefab in that scene.
  /// @param component Component name.
  /// @param field Field name.
  /// @return The value text, or null when neither sets it and the component's default applies.
  const char *component_value(const sdk::SceneDocument &scene, const sdk::SceneObject &object, std::string_view component,
                              const char *field);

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
