#pragma once
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace editor {
// Run once for a requested deletion, not per frame. Includes saved scene and
// prefab/include references plus mesh -> material -> texture dependencies.
std::set<std::filesystem::path> scene_3d_references(const std::filesystem::path &root,
                                                  const std::vector<std::string> &scenes);
}
