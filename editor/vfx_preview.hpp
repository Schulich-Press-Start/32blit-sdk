#pragma once

#include "effect_editor.hpp"

#include <filesystem>
#include <memory>
#include <string>
#include <string_view>

struct SDL_Renderer;

namespace editor {
  /// @brief Reports whether a name ends in ".vfx.json".
  /// @param path File name or path.
  /// @return True for a 2D effect.
  bool is_vfx_descriptor(std::string_view path);
  /// @brief Reports whether a name ends in ".vfx3d.json".
  /// @param path File name or path.
  /// @return True for a 3D effect.
  bool is_vfx3d_descriptor(std::string_view path);
  /// @brief Reports whether a path is a valid project-relative 2D effect, as the runtime would accept it.
  /// @param path Project-relative path.
  /// @return True when the path is safe and ends in ".vfx.json".
  bool is_vfx_project_path(std::string_view path);
  /// @brief Reads a text file that an effect uses.
  /// @param root Canonical project root.
  /// @param name Project-relative path.
  /// @return Its contents.
  /// @throws std::runtime_error When it is missing, too large or outside the project.
  std::string read_effect_file(const std::filesystem::path &root, std::string_view name);

  /// @brief Create the editor for one .vfx.json document.
  /// @param renderer Renderer for sprite textures.
  /// @param root Canonical project root, for sprite and audio paths.
  /// @return The editor.
  std::unique_ptr<EffectEditor> make_vfx_editor(SDL_Renderer *renderer, const std::filesystem::path &root);
}
