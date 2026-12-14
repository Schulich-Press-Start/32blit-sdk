#pragma once

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <filesystem>
#include <iterator>
#include <stdexcept>
#include <string>

namespace editor {
  /// @brief Shows the system Open dialog without changing the process working directory.
  /// @param root Project root.
  /// @param filter Win32 filter string: pairs of NUL-terminated label and pattern, ending in a double NUL.
  /// @return A project-relative path for a file inside the project, an absolute path for a file outside it (an import
  ///   source), or an empty string when the user cancels.
  /// @throws std::runtime_error When the dialog cannot be shown.
  inline std::string browse_project_file(const std::filesystem::path &root, const wchar_t *filter) {
    wchar_t name[32768]{};
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = GetActiveWindow();
    dialog.lpstrFilter = filter;
    dialog.lpstrFile = name;
    dialog.nMaxFile = static_cast<DWORD>(std::size(name));
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if(!GetOpenFileNameW(&dialog)) {
      if(CommDlgExtendedError()) throw std::runtime_error("Could not open the system file picker.");
      return {};
    }
    const std::filesystem::path source(name);
    const auto relative = source.lexically_relative(root);
    return !relative.empty() && *relative.begin() != ".." ? relative.generic_u8string() : source.generic_u8string();
  }
  /// @brief browse_project_file() limited to PNG images.
  /// @param root Project root.
  /// @return As browse_project_file().
  inline std::string browse_png(const std::filesystem::path &root) {
    return browse_project_file(root, L"PNG images (*.png)\0*.png\0");
  }
}
#endif
