#include "project_path.hpp"

#include <algorithm>
#include <system_error>

namespace sdk {
  namespace fs = std::filesystem;

  bool path_inside(const fs::path &root, const fs::path &absolute) {
    const auto relative = absolute.lexically_relative(root);
    return !relative.empty() && !relative.has_root_path() && *relative.begin() != "..";
  }

  bool resolve_project_path(const fs::path &root, std::string_view relative, fs::path &out, std::string &error) {
    if(relative.empty() || relative.find_first_of(":\\") != relative.npos ||
       std::any_of(relative.begin(), relative.end(), [](unsigned char c) { return c < 32 || c == 127; })) {
      error = "Expected a project-relative path using /.";
      return false;
    }
    const auto requested = fs::u8path(relative);
    if(requested.has_root_path() || std::find(requested.begin(), requested.end(), "..") != requested.end()) {
      error = "Path must stay inside the project.";
      return false;
    }
    // weakly_canonical follows links in the part that exists, so a link out of the project is caught.
    std::error_code code;
    auto resolved = fs::weakly_canonical(root / requested, code);
    if(code || !path_inside(root, resolved)) {
      error = "Cannot resolve this path inside the project.";
      return false;
    }
    out = std::move(resolved);
    return true;
  }
}
