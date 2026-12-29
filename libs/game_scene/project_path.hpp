#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace sdk {
  /// @brief Check that an absolute path is the root or lies beneath it, lexically.
  /// @param root Canonical directory.
  /// @param absolute Canonical or weakly canonical path to test.
  /// @return true for the root itself and paths inside it; false for other drives and parents.
  bool path_inside(const std::filesystem::path &root, const std::filesystem::path &absolute);

  /// @brief Resolve a project-relative path, refusing anything that leaves the project.
  /// Rejects empty text, drive prefixes, backslashes, control characters, absolute paths
  /// and ".." parts, then resolves links in the existing part of the path and refuses a
  /// result outside root. The file itself need not exist. "." names the root.
  /// @param root Canonical project directory.
  /// @param relative Project-relative path using '/'.
  /// @param out Receives the resolved absolute path on success.
  /// @param error Receives the reason on failure.
  /// @return true when the path resolves inside the project.
  bool resolve_project_path(const std::filesystem::path &root, std::string_view relative,
                            std::filesystem::path &out, std::string &error);
}
