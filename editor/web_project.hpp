#pragma once
#include <filesystem>
#include <string_view>

namespace editor {
  /// @brief Path in the browser's virtual file system where the page places an uploaded project zip.
  inline constexpr char web_import_zip[] = "/editor-import.zip";
  /// @brief Path where pack_web_project() writes the zip the page offers for download.
  inline constexpr char web_export_zip[] = "/editor-export.zip";

  /// @brief Extracts web_import_zip into a new staging folder.
  /// @param staging Folder to create and extract into.
  /// @return The project root inside the staging folder.
  /// @throws std::runtime_error When the zip is unreadable, unsafe or has no project.
  std::filesystem::path unpack_web_project(const std::filesystem::path &staging);
  /// @brief Creates a new empty project in a new staging folder.
  /// @param staging Folder to create the project in.
  /// @param name Project name.
  /// @return The new project's root.
  /// @throws std::runtime_error When the name breaks the project-name rules or a starter file cannot be written.
  std::filesystem::path create_web_project(const std::filesystem::path &staging, std::string_view name);
  /// @brief Zips a project into web_export_zip.
  /// @param root Project root.
  /// @throws std::runtime_error When the zip cannot be written.
  void pack_web_project(const std::filesystem::path &root);
}
