#pragma once

#include "../libs/world/registry.hpp"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

namespace editor {
  /// @brief Checks the project-relative path rule shared by every editor panel.
  ///
  /// The SDK rule rejects empty, absolute and drive-relative paths, backslashes, control characters, and empty, `.` or
  /// `..` components. On Windows a component may not end in `.` or a space either, because Windows silently strips
  /// them and two different names would then reach one file.
  /// @param path Path written with `/` separators.
  /// @return True when the path is a safe project-relative path.
  inline bool valid_relative_path(std::string_view path) {
    if(!sdk::valid_project_relative_path(path)) return false;
#ifdef _WIN32
    for(size_t end = path.find('/'); ; end = path.find('/')) {
      const auto part = path.substr(0, end);
      if(part.back() == '.' || part.back() == ' ') return false;
      if(end == path.npos) break;
      path.remove_prefix(end + 1);
    }
#endif
    return true;
  }

  /// @brief Reports whether a folder holds build output, which the editor neither lists nor watches.
  /// @param name Folder name.
  /// @return True for a build or cache folder.
  inline bool skip_directory(std::string_view name) {
    return name == "build" || name.substr(0, 6) == "build-" || name.substr(0, 12) == "cmake-build-" ||
           name == "CMakeFiles" || name == "_deps" || name == "__pycache__";
  }

  /// @brief Converts user or file input to a checked project-relative path.
  /// @param path Path written with `/` separators.
  /// @return The path, ready to append to the project root.
  /// @throws std::runtime_error When valid_relative_path() rejects the path.
  inline std::filesystem::path checked_relative_path(std::string_view path) {
    if(!valid_relative_path(path))
      throw std::runtime_error("Expected a project-relative path using / without '.', '..', ':' or a trailing dot or space: " +
                               std::string(path));
    return std::filesystem::u8path(path);
  }

  /// @brief Resolves a project-relative path to a file inside the project.
  ///
  /// Links are followed, so the result is where the bytes really live; compare it with `root / relative` to refuse
  /// aliases.
  /// @param root Canonical project root.
  /// @param relative Project-relative path; it must pass valid_relative_path().
  /// @param must_exist True to require an existing regular file; false also accepts a missing file.
  /// @return The canonical file path, or an empty path when the file is outside the project, is not a regular file, or
  ///   is required and missing.
  inline std::filesystem::path resolve_project_file(const std::filesystem::path &root, const std::filesystem::path &relative,
                                                    bool must_exist) {
    namespace fs = std::filesystem;
    if(root.empty() || !valid_relative_path(relative.generic_u8string())) return {};
    std::error_code error;
    const auto path = must_exist ? fs::canonical(root / relative, error) : fs::weakly_canonical(root / relative, error);
    if(error) return {};
    const auto inside = path.lexically_relative(root);
    if(inside.empty() || *inside.begin() == "..") return {};
    const auto status = fs::status(path, error);
    if(fs::exists(status) ? !fs::is_regular_file(status) : must_exist) return {};
    return path;
  }
}
