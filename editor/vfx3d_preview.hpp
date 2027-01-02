#pragma once

#include "effect_editor.hpp"
#include "../libs/world/three_d_components.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace editor {
  /// @brief What the 3D view shows of an effect file that is being edited.
  struct EffectView3D {
    /// Project-relative .vfx3d.json, which names the view.
    std::string_view path;
    /// The effect as document text.
    const std::string *text = nullptr;
    /// Changes with the text.
    uint64_t revision = 0;
    /// Moment to show, in milliseconds since the start.
    uint32_t time_ms = 0;
    /// Metres the effect reaches, for the first view and the Fit button.
    float reach = 1;
    /// Read the files it uses again.
    bool reload = false;
    /// Frame the effect again.
    bool fit = false;
    /// Show a floor, and use bright surroundings.
    bool floor = true, bright = false;
    /// Spot light whose cone to draw; null for none.
    const sdk::Light3DValue *spot = nullptr;
  };
  /// @brief What an effect cost in the last frame, and why it cannot be shown.
  struct EffectResult3D {
    /// Empty while the effect shows.
    std::string error;
    /// Living particles.
    uint32_t particles = 0;
    /// Pixels it covers in a frame of 320 by 240.
    uint32_t pixels = 0;
    /// The part of `pixels` that images and meshes cover.
    uint32_t image_pixels = 0;
    /// See-through triangles.
    size_t triangles = 0;
  };
  /// @brief Draws the view in the rest of the window. Empty in the web editor, which has no 3D renderer.
  using DrawEffect3D = std::function<EffectResult3D(const EffectView3D &)>;

  /// @brief Rough time an effect takes on the Miyoo Mini Plus.
  /// @param result Its last frame.
  /// @return Milliseconds per frame.
  float effect_cost_ms(const EffectResult3D &result) noexcept;

  /// @brief Create the editor for one .vfx3d.json document.
  /// @param root Canonical project root, for sprite and audio files.
  /// @param path Project-relative path of the document.
  /// @param draw Draws the 3D view.
  /// @return The editor.
  std::unique_ptr<EffectEditor> make_vfx3d_editor(const std::filesystem::path &root, std::string path, DrawEffect3D draw);
}
