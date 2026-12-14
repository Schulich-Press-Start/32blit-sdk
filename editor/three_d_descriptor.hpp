#pragma once

#include "../libs/game_scene/project_assets.hpp"

#include <filesystem>
#include <string_view>

namespace editor {
/// @brief Reports whether a project file is a 3D mesh or material descriptor.
/// @param relative Project-relative path.
/// @return True for `*.mesh.json` and `*.material.json`.
inline bool is_three_d_descriptor(const std::filesystem::path &relative) {
  const auto kind = relative.stem().extension();
  return relative.extension() == ".json" && (kind == ".mesh" || kind == ".material");
}

/// @brief Checks the new contents of a mesh or material descriptor before they are saved.
///
/// The contents are checked as if they were already saved at @p relative, so the path limit applies to the real file,
/// not to a temporary copy. Other files pass unchecked.
/// @param root Project root.
/// @param relative Project-relative path the contents will be saved to.
/// @param contents New file contents.
/// @throws sdk::ProjectAssetError When the game would reject the descriptor or anything it references.
inline void check_three_d_descriptor(const std::filesystem::path &root, const std::filesystem::path &relative,
                                     std::string_view contents) {
  if(!is_three_d_descriptor(relative)) return;
  sdk::ProjectAssets assets(root);
  const auto key = relative.generic_u8string();
  if(relative.stem().extension() == ".mesh") assets.check_mesh3d(key, contents);
  else assets.check_material3d(key, contents);
}
}
