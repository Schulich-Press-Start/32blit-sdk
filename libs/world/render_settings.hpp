#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>

#include "../../32blit/engine/render_timing.hpp"

namespace sdk {
  /// @brief The render settings of blit-project.json, applied by GameScene::open().
  struct RenderSettings {
    /// @brief Target render rate, from 1 to blit::max_render_rate frames per second.
    uint16_t render_fps = 60;
    /// @brief Draw positions between the last two fixed updates (GameScene::set_motion_interpolation).
    bool motion_interpolation = false;
  };

  namespace detail {
    inline std::runtime_error render_fps_error() {
      return std::runtime_error("render_fps must be an integer from 1 to " + std::to_string(blit::max_render_rate) + ".");
    }
  }

  /// @brief Read render_fps and motion_interpolation from a parsed blit-project.json.
  /// Project settings shared by runtime and authoring; no renderer dependency.
  /// @param manifest The manifest object.
  /// @return The settings; missing keys keep their defaults (60 and false).
  /// @throws std::runtime_error for a value of the wrong type or out of range.
  template<typename Json>
  RenderSettings read_render_settings(const Json &manifest) {
    RenderSettings settings;
    if(const auto fps = manifest.find("render_fps"); fps != manifest.end()) {
      if(!fps->is_number_integer() ||
         (!fps->is_number_unsigned() && fps->template get<int64_t>() < 1))
        throw detail::render_fps_error();
      const auto value = fps->template get<uint64_t>();
      if(value < 1 || value > blit::max_render_rate) throw detail::render_fps_error();
      settings.render_fps = static_cast<uint16_t>(value);
    }
    if(const auto interpolation = manifest.find("motion_interpolation"); interpolation != manifest.end()) {
      if(!interpolation->is_boolean()) throw std::runtime_error("motion_interpolation must be true or false.");
      settings.motion_interpolation = interpolation->template get<bool>();
    }
    return settings;
  }

  /// @brief Write render_fps and motion_interpolation into a manifest.
  /// @param manifest The manifest object to change.
  /// @param settings The values to store.
  /// @throws std::runtime_error when render_fps is out of range.
  template<typename Json>
  void write_render_settings(Json &manifest, RenderSettings settings) {
    if(settings.render_fps < 1 || settings.render_fps > blit::max_render_rate)
      throw detail::render_fps_error();
    manifest["render_fps"] = settings.render_fps;
    manifest["motion_interpolation"] = settings.motion_interpolation;
  }
}
