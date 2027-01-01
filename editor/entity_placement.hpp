#pragma once

#include "scene.hpp"

#include <algorithm>
#include <string>
#include <string_view>

namespace editor {
  /// @brief A free entity key made from a name, such as an asset's file name: "stone-wall" becomes "stone_wall", then
  /// "stone_wall2" when that is taken.
  /// @param scene Scene that gets the entity.
  /// @param name Wanted name; characters a key cannot hold become underscores.
  /// @return A key that no placed entity uses as its key or its name.
  inline std::string unique_entity_key(const sdk::SceneDocument &scene, std::string_view name) {
    std::string base(name.empty() ? std::string_view("entity") : name);
    for(char &c : base)
      if(!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) c = '_';
    std::string key = base.substr(0, sdk::string_field_size - 1);
    const auto taken = [&](const sdk::SceneObject &object) { return !object.prefab && (key == object.key || key == object.name); };
    for(unsigned n = 2; std::any_of(scene.objects().begin(), scene.objects().end(), taken); ++n) {
      const auto suffix = std::to_string(n);
      key = base.substr(0, sdk::string_field_size - 1 - suffix.size()) + suffix;
    }
    return key;
  }
}
