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
  // Return a project-relative existing file, an absolute import source, or
  // an empty string for cancellation. Keep the process working directory intact.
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
  inline std::string browse_png(const std::filesystem::path &root) {
    return browse_project_file(root, L"PNG images (*.png)\0*.png\0");
  }
}
#endif
