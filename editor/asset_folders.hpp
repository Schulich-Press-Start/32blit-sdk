#pragma once

#include <filesystem>
#include <stdexcept>

namespace editor {
  /// @brief Creates a conventional folder, and each missing folder above it, inside the project.
  ///
  /// Only the editor's conventional folders are created this way, never arbitrary typed paths.
  /// @param root Project root.
  /// @param folder Project-relative conventional folder, such as "assets/vfx".
  /// @throws std::runtime_error When a part of the folder exists but is not a plain directory inside the project.
  inline void ensure_asset_folder(const std::filesystem::path &root, const std::filesystem::path &folder) {
    namespace fs = std::filesystem;
    if(root.empty()) throw std::runtime_error("Open a project first.");
    auto path = root;
    for(const auto &part : folder) {
      path /= part;
      const auto status = fs::symlink_status(path);
      if(status.type() == fs::file_type::not_found) fs::create_directory(path);
      else if(!fs::is_directory(status) || fs::canonical(path) != path)
        throw std::runtime_error("The default asset folder must be a directory inside the project.");
    }
  }
}
