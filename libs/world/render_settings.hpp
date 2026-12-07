#pragma once

#include <cstdint>
#include <stdexcept>

namespace sdk {
  struct RenderSettings {
    uint16_t render_fps = 60;
    bool motion_interpolation = false;
  };

  /// Project settings shared by runtime and authoring; no renderer dependency.
  template<typename Json>
  RenderSettings read_render_settings(const Json &manifest) {
    RenderSettings settings;
    if(const auto fps = manifest.find("render_fps"); fps != manifest.end()) {
      constexpr const char *error = "render_fps must be an integer from 1 to 240.";
      if(!fps->is_number_integer() ||
         (!fps->is_number_unsigned() && fps->template get<int64_t>() < 1))
        throw std::runtime_error(error);
      const auto value = fps->template get<uint64_t>();
      if(value < 1 || value > 240) throw std::runtime_error(error);
      settings.render_fps = static_cast<uint16_t>(value);
    }
    if(const auto interpolation = manifest.find("motion_interpolation"); interpolation != manifest.end()) {
      if(!interpolation->is_boolean()) throw std::runtime_error("motion_interpolation must be true or false.");
      settings.motion_interpolation = interpolation->template get<bool>();
    }
    return settings;
  }

  template<typename Json>
  void write_render_settings(Json &manifest, RenderSettings settings) {
    if(settings.render_fps < 1 || settings.render_fps > 240)
      throw std::runtime_error("render_fps must be an integer from 1 to 240.");
    manifest["render_fps"] = settings.render_fps;
    manifest["motion_interpolation"] = settings.motion_interpolation;
  }
}
