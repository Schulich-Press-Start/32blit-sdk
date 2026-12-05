#pragma once

#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <nlohmann/json.hpp>

namespace sdk {
  struct RenderProfile3D {
    uint16_t width = 0, height = 0;
    bool selected() const noexcept { return width != 0; }
  };

  inline constexpr std::array<RenderProfile3D, 4> render_profiles3d{{
    {160, 120}, {320, 240}, {480, 272}, {640, 480}
  }};

  constexpr bool supported_render_profile3d(uint64_t width, uint64_t height) noexcept {
    for(const auto profile : render_profiles3d)
      if(width == profile.width && height == profile.height) return true;
    return false;
  }

  inline std::string render_profile3d_key(RenderProfile3D profile) {
    return std::to_string(profile.width) + "x" + std::to_string(profile.height);
  }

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
    return {static_cast<uint16_t>(w), static_cast<uint16_t>(h)};
  }

  template<typename Json>
  void write_render_profile3d(Json &manifest, RenderProfile3D profile) {
    if(!profile.width && !profile.height) { manifest.erase("render3d"); return; }
    if(!supported_render_profile3d(profile.width, profile.height))
      throw std::runtime_error("Choose a supported game/preview 3D resolution or Build default.");
    // Keep unrelated settings, including future fields in the render3d object.
    manifest["render3d"]["width"] = profile.width;
    manifest["render3d"]["height"] = profile.height;
  }
}
