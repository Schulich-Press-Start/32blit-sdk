#pragma once

#include "scene.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  struct SceneRenameTarget {
    std::string source, key;
    bool prefab = false;
  };

  struct SceneRenameFile {
    std::string path, before, after;
  };

  // The metadata is borrowed only during preparation. Paths are project-relative.
  // Includes are resolved per root catalogue, not by matching text globally.
  std::vector<SceneRenameFile> prepare_scene_rename(const std::filesystem::path &root,
      const std::vector<std::string> &scenes, const sdk::ComponentInfo *types, uint16_t count,
      const SceneRenameTarget &target, std::string_view replacement);

  // Validate exact saved destination bytes against today's saved include graph.
  // History uses this rather than applying rename heuristics in reverse.
  void validate_scene_rename(const std::filesystem::path &root,
      const std::vector<std::string> &scenes, const sdk::ComponentInfo *types, uint16_t count,
      const std::vector<SceneRenameFile> &files, bool undo = false);

  // Checks every expected disk version before publishing; undo reverses the bytes.
  // Conflicts or I/O failures throw std::runtime_error without discarding user edits.
  void publish_scene_rename(const std::filesystem::path &root,
      const std::vector<SceneRenameFile> &files, bool undo = false);
}
