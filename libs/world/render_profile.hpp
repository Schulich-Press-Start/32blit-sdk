#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <nlohmann/json.hpp>

namespace sdk {
  /// @brief A project's 3D render size (render3d in blit-project.json); zero means the build default.
  struct RenderProfile3D {
    uint16_t width = 0, height = 0;
    /// @brief Guard band columns on each side of the screen (render3d.guard_band): 0, 16 or 32.
    /// Saved only with a selected size; see BLIT3D_GUARD_BAND.
    uint16_t guard_band = 0;
    /// @brief Screen pixels per 3D pixel in each direction (render3d.output_scale): 1 or 2.
    /// Saved only with a selected size; see BLIT3D_OUTPUT_SCALE.
    uint16_t output_scale = 1;
    /// @brief Test whether a size is selected.
    /// @return false for the build default.
    bool selected() const noexcept { return width != 0; }
  };
  /** @var RenderProfile3D::width
      @brief Width in pixels; 0 when no size is selected. */
  /** @var RenderProfile3D::height
      @brief Height in pixels; 0 when no size is selected. */

  /// @brief The guard band choices: off, 16 or 32 columns a side.
  inline constexpr std::array<uint16_t, 3> render_guard_bands3d{{0, 16, 32}};

  /// @brief Test whether a guard band is one of render_guard_bands3d.
  /// @param columns Columns on each side.
  /// @return true for 0, 16 or 32.
  constexpr bool supported_render_guard_band3d(uint64_t columns) noexcept {
    for(const auto choice : render_guard_bands3d)
      if(columns == choice) return true;
    return false;
  }

  /// @brief The supported 3D render sizes: 160x120, 320x240, 480x272 and 640x480.
  inline constexpr std::array<RenderProfile3D, 4> render_profiles3d{{
    {160, 120}, {320, 240}, {480, 272}, {640, 480}
  }};

  /// @brief Test whether a size is one of render_profiles3d.
  /// @param width Width in pixels.
  /// @param height Height in pixels.
  /// @return true for a supported size.
  constexpr bool supported_render_profile3d(uint64_t width, uint64_t height) noexcept {
    for(const auto profile : render_profiles3d)
      if(width == profile.width && height == profile.height) return true;
    return false;
  }

  /// @brief Test whether a 3D size can be shown at an output scale. 2 needs a doubled size that is
  /// itself a supported screen: 160x120 and 320x240.
  /// @param profile The size.
  /// @param scale The output scale.
  /// @return true for 1, and for 2 with a size that supports it.
  constexpr bool supported_render_output_scale3d(RenderProfile3D profile, uint64_t scale) noexcept {
    return scale == 1 || (scale == 2 && supported_render_profile3d(profile.width * 2u, profile.height * 2u));
  }

  /// @brief Change only the size of a profile. The guard band stays, and the output scale stays where
  /// the new size supports it; the build default has neither.
  /// @param current The profile to change.
  /// @param size The new size; its other fields are ignored.
  /// @return The new profile.
  inline RenderProfile3D resize_render_profile3d(RenderProfile3D current, RenderProfile3D size) noexcept {
    if(!size.selected()) return {};
    size.guard_band = current.guard_band;
    size.output_scale = supported_render_output_scale3d(size, current.output_scale) ? current.output_scale : uint16_t(1);
    return size;
  }

  /// @brief The "WxH" key of a 3D size, used for preview_profiles, such as "320x240".
  /// @param profile The size.
  /// @return The key text.
  inline std::string render_profile3d_key(RenderProfile3D profile) {
    return std::to_string(profile.width) + "x" + std::to_string(profile.height);
  }

  /// @brief The `--panel` value that shows a profile's whole screen: its size times its output scale.
  /// @param profile The profile.
  /// @return The "WxH" text, such as "640x480" for 320x240 at an output scale of 2.
  inline std::string render_profile3d_panel(RenderProfile3D profile) {
    return std::to_string(profile.width * profile.output_scale) + "x" + std::to_string(profile.height * profile.output_scale);
  }

  /// @brief Read render3d from a parsed blit-project.json.
  /// @param manifest The manifest object.
  /// @return The size, guard band and output scale, or the build default (0x0) when render3d is absent.
  /// @throws std::runtime_error when render3d is not a supported width and height, its guard_band is not 0, 16 or 32,
  /// or its output_scale is not 1, or 2 with a size that supports it.
  template<typename Json>
  RenderProfile3D read_render_profile3d(const Json &manifest) {
    const auto value = manifest.find("render3d");
    if(value == manifest.end()) return {};
    constexpr const char *error = "render3d requires integer width and height: 160x120, 320x240, 480x272 or 640x480.";
    if(!value->is_object()) throw std::runtime_error(error);
    const auto width = value->find("width"), height = value->find("height");
    if(width == value->end() || height == value->end() || !width->is_number_integer() || !height->is_number_integer())
      throw std::runtime_error(error);
    if((!width->is_number_unsigned() && width->template get<int64_t>() <= 0) ||
       (!height->is_number_unsigned() && height->template get<int64_t>() <= 0)) throw std::runtime_error(error);
    const auto w = width->template get<uint64_t>(), h = height->template get<uint64_t>();
    if(!supported_render_profile3d(w, h)) throw std::runtime_error(error);
    uint16_t guard = 0;
    if(const auto band = value->find("guard_band"); band != value->end()) {
      if(!band->is_number_unsigned() || !supported_render_guard_band3d(band->template get<uint64_t>()))
        throw std::runtime_error("render3d.guard_band must be 0, 16 or 32.");
      guard = static_cast<uint16_t>(band->template get<uint64_t>());
    }
    RenderProfile3D profile{static_cast<uint16_t>(w), static_cast<uint16_t>(h), guard};
    if(const auto scale = value->find("output_scale"); scale != value->end()) {
      if(!scale->is_number_unsigned() || !supported_render_output_scale3d(profile, scale->template get<uint64_t>()))
        throw std::runtime_error("render3d.output_scale must be 1, or 2 with a 160x120 or 320x240 size.");
      profile.output_scale = static_cast<uint16_t>(scale->template get<uint64_t>());
    }
    return profile;
  }

  /// @brief Write render3d into a manifest, keeping its other fields; 0x0 removes it.
  /// @param manifest The manifest object to change.
  /// @param profile The size to store.
  /// @throws std::runtime_error for an unsupported size, guard band or output scale.
  template<typename Json>
  void write_render_profile3d(Json &manifest, RenderProfile3D profile) {
    if(!profile.width && !profile.height) { manifest.erase("render3d"); return; }
    if(!supported_render_profile3d(profile.width, profile.height))
      throw std::runtime_error("Choose a supported game/preview 3D resolution or Build default.");
    if(!supported_render_guard_band3d(profile.guard_band)) throw std::runtime_error("Choose a guard band of Off, 16 or 32.");
    if(!supported_render_output_scale3d(profile, profile.output_scale))
      throw std::runtime_error("Choose an output scale of 1, or 2 with a 160x120 or 320x240 size.");
    // Keep unrelated settings, including future fields in the render3d object.
    manifest["render3d"]["width"] = profile.width;
    manifest["render3d"]["height"] = profile.height;
    if(profile.guard_band) manifest["render3d"]["guard_band"] = profile.guard_band;
    else manifest["render3d"].erase("guard_band");
    if(profile.output_scale != 1) manifest["render3d"]["output_scale"] = profile.output_scale;
    else manifest["render3d"].erase("output_scale");
  }
}
