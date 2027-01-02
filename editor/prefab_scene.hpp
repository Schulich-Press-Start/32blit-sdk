#pragma once

#include "scene.hpp"

#include <cstdint>
#include <string>

namespace editor {
  /// @brief A scene that holds one prefab on its own, so that the 3D view can show it without placing it.
  struct PrefabScene {
    /// @brief The scene: the prefab as a placed entity, and a light when the prefab brings none.
    sdk::SceneDocument document{sdk::SceneLimits{}};
    /// @brief Index of that entity.
    uint32_t object = sdk::scene_end;
    /// @brief Why there is nothing to see, or which components are left out because they are unfinished. Empty when
    /// everything is shown.
    std::string reason;
  };
  /// @brief Name under which the 3D context keeps a scene's prefab view, beside its mesh previews.
  /// @param scene Project-relative scene path.
  /// @return A name that no .mesh.json file can have.
  inline std::string prefab_view_name(const std::string &scene) { return "prefab of " + scene; }

  /// @brief Copies the parts of a prefab that can be seen or collided with. References to other entities are left out.
  /// @param source The scene that defines the prefab; it is only read.
  /// @param prefab Index of the prefab in it.
  /// @param types Component metadata of the scene; must outlive the result.
  /// @param count Number of types.
  /// @param out Receives the scene.
  /// @return False when it cannot be built; the reason then says why.
  bool build_prefab_scene(const sdk::SceneDocument &source, uint32_t prefab, const sdk::ComponentInfo *types, uint16_t count,
                          PrefabScene &out);
}
