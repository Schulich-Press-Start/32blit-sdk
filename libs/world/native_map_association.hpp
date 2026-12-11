#pragma once

#include "scene.hpp"
#include "types/map.hpp"
#include <stdexcept>
#include <string>
#include <string_view>

namespace sdk {
  /// @brief Find the native .map a parsed scene uses.
  /// The root's `# blit-map` marker wins, then a .map with the root's base name, then the single map
  /// of its included scenes. Resolves only native associations from a scene catalogue already parsed by
  /// the shared scene reader; no Tiled parser is involved.
  /// @param document The parsed scene or snapshot.
  /// @param read_text Called as read_text(path) for a scene's text; may return a string or a borrowed
  ///   view, consumed before the next callback.
  /// @param exists Called as exists(path); true when the project file exists.
  /// @return The project-relative map path, or empty when the scene has no map.
  /// @throws std::invalid_argument for an unsafe or missing marker path, or included scenes naming
  ///   different maps.
  template<class ReadText, class Exists>
  std::string native_scene_map(const SceneDocument &document, ReadText &&read_text, Exists &&exists) {
    const auto select = [&](std::string_view scene) {
      const auto text = read_text(scene);
      const auto marker = blit::scene_map_path(text);
      if(!marker.empty()) {
        if(!valid_project_relative_path(marker)) throw std::invalid_argument("Scene native map marker must use a safe project-relative path.");
        if(!exists(marker)) throw std::invalid_argument("Scene's explicit native map asset is missing.");
        return std::string(marker);
      }
      std::string path(scene);
      const auto slash = path.find_last_of('/'), dot = path.find_last_of('.');
      if(dot != std::string::npos && (slash == std::string::npos || dot > slash)) path.resize(dot);
      path += ".map";
      return exists(path) ? path : std::string{};
    };
    const auto root = document.snapshot() ? document.snapshot_source() :
      document.sources().empty() ? std::string_view{} : std::string_view(document.sources().front().path);
    if(root.empty()) return {};
    if(auto map = select(root); !map.empty()) return map;
    // Use the authored catalogue to retain include associations on restore.
    if(document.snapshot()) return {};
    std::string result;
    for(size_t i = 1; i < document.sources().size(); ++i) {
      auto map = select(document.sources()[i].path);
      if(map.empty() || map == result) continue;
      if(!result.empty()) throw std::invalid_argument("Included scenes select different native maps; give the root its own map association.");
      result = std::move(map);
    }
    return result;
  }
}
