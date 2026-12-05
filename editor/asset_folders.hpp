#pragma once

#include <filesystem>
#include <stdexcept>

namespace editor {
  // Only create the conventional directories, never arbitrary typed paths.
  inline void ensure_asset_folder(const std::filesystem::path &root, const std::filesystem::path &folder) {
    namespace fs = std::filesystem;
    if(root.empty()) throw std::runtime_error("Open a project first.");
    const auto ensure = [](const fs::path &path) {
      const auto status = fs::symlink_status(path);
      if(status.type() == fs::file_type::not_found) fs::create_directory(path);
      else if(!fs::is_directory(status) || fs::canonical(path) != path)
        throw std::runtime_error("The default asset folder must be a directory inside the project.");
    };
    ensure(root / "assets");
    ensure(root / folder);
  }
}
