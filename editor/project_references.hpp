#pragma once
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace editor {
/// @brief Lists the 3D asset files the saved scenes depend on, so deleting one can be refused.
///
/// Covers scene, prefab and include references plus mesh -> material -> texture dependencies. Reads every scene from
/// disk, so run it once per requested deletion, not per frame.
/// @param root Project root.
/// @param scenes Project-relative scene paths.
/// @return Absolute paths of every referenced file.
std::set<std::filesystem::path> scene_3d_references(const std::filesystem::path &root,
                                                  const std::vector<std::string> &scenes);
}
