#pragma once

#include "../libs/game_scene/vfx3d_descriptor.hpp"
#include "../libs/game_scene/vfx_descriptor.hpp"
#include "../libs/world/three_d_components.hpp"

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace editor {
  /// @brief What a new 3D effect can start as.
  struct EffectStart3D {
    /// Name in the list, and of the new effect.
    const char *name;
    /// One line about it.
    const char *hint;
  };
  /// @brief The starting points, in the order of the list. The first is an empty effect.
  /// @return A list that lives as long as the program.
  const std::vector<EffectStart3D> &effect_starts3d();
  /// @brief Build a starting point.
  /// @param index Index into effect_starts3d().
  /// @return The effect. Its pictures and meshes come from effect_start_files3d().
  sdk::detail::Vfx3DDescriptor make_effect_start3d(size_t index);
  /// @brief Build the effect file that looks like a ParticleEmitter3D.
  /// @param emitter The component; its fields become part of the effect.
  /// @param name Name of the effect.
  /// @return The effect.
  sdk::detail::Vfx3DDescriptor make_emitter_effect3d(const sdk::ParticleEmitter3D &emitter, std::string name);
  /// @brief Build a 3D effect that looks like a 2D one seen from the front.
  /// @param flat The 2D effect; only its first eight layers fit.
  /// @param pixels_per_metre How many of its pixels are one metre.
  /// @param frame_size Returns the width and height of a sprite's pictures in pixels, or throws.
  /// @return The effect.
  sdk::detail::Vfx3DDescriptor make_effect_from_2d(const sdk::detail::VfxDescriptor &flat, float pixels_per_metre,
                                                   const std::function<std::pair<float, float>(const std::string &)> &frame_size);

  /// @brief A file that belongs to a starting point.
  struct EffectStartFile {
    /// Project-relative path.
    std::string path;
    /// Its contents.
    std::string bytes;
  };
  /// @brief The pictures, meshes and materials that an effect made by make_effect_start3d() uses.
  /// @param effect The effect.
  /// @return The files; empty for effects that need none.
  std::vector<EffectStartFile> effect_start_files3d(const sdk::detail::Vfx3DDescriptor &effect);
  /// @brief Write the files that the project does not have yet. Files that exist stay as they are.
  /// @param root Canonical project root.
  /// @param files From effect_start_files3d().
  /// @throws std::runtime_error When a file cannot be written.
  void add_effect_start_files(const std::filesystem::path &root, const std::vector<EffectStartFile> &files);
}
