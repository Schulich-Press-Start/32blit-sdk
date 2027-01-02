#pragma once

#include "three_d_components.hpp"

#include <cstdint>
#include <cstring>
#include <iterator>
#include <string>

namespace editor {
/// @brief What fills the sky, derived from Sky3D::picture.
enum class SkyBackground { BuiltIn, Picture };
/// @brief Which clouds are drawn, derived from Sky3D::clouds, picture_clouds and cloud_picture.
enum class SkyClouds { None, BuiltIn, Shape };

/// @brief A ready-made look for Sky3D. Choosing one only writes ordinary fields.
struct SkyPreset {
  /// Shown in the list.
  const char *name;
  /// Tooltip.
  const char *help;
  /// Sky3D::time.
  float time;
  /// Tints of the sky, horizon and ground.
  sdk::Color3D sky, horizon, ground;
  /// Sky3D::clouds; the cloud values after it only count when this is above 0.
  float clouds;
  /// Sky3D::cloud_speed, cloud_softness, cloud_detail and cloud_size.
  float speed = 1, softness = 1, detail = .5f, size = 1;
  /// Tints of the clouds and their shaded parts.
  sdk::Color3D cloud{}, shade{};
};

/// @brief The looks in the order of the list.
inline constexpr SkyPreset sky_presets[] = {
  {"Clear Day", "A blue sky at noon with a few clouds.", 12, {}, {}, {}, .25f},
  {"Sunset", "A low sun with a warm horizon and broken clouds.", 17.5f, {}, {}, {}, .45f},
  {"Starry Night", "A clear night with the moon and stars.", 0, {}, {}, {}, 0},
  {"Storm", "Dark clouds that move fast. For rain, add a Weather3D component; it is separate.", 15, {150, 160, 175}, {170, 175, 180}, {170, 170, 170},
   .9f, 4, .7f, .6f, 1, {170, 175, 185}, {150, 155, 170}},
  {"Alien Teal", "A teal sky with orange cartoon clouds.", 16, {0, 180, 165}, {255, 205, 140}, {60, 110, 110},
   .45f, 1, .1f, .2f, 1, {255, 165, 85}, {225, 100, 95}},
};
inline constexpr int sky_preset_count = int(std::size(sky_presets));

/// @brief What the inspector remembers about one entity's sky while the editor is open, so that switching a choice
/// back and forth loses nothing. Never saved.
struct SkyChoices {
  /// The images that were in use before another choice took them out.
  std::string picture, cloud_picture;
  /// The cloud amount before None.
  float clouds = sdk::Sky3D{}.clouds;
  /// Picture or My shape was chosen, but no image yet.
  bool choosing_picture = false, choosing_shape = false;

  /// @brief Forget a choice that a loaded value has settled. Call it before reading the choices.
  /// @param value The sky as it is now.
  void settle(const sdk::Sky3D &value) {
    if(*value.picture) choosing_picture = false;
    if(*value.cloud_picture || clouds_in(value) == SkyClouds::None) choosing_shape = false;
  }
  /// @brief The background the inspector shows.
  SkyBackground background(const sdk::Sky3D &value) const {
    return *value.picture || choosing_picture ? SkyBackground::Picture : SkyBackground::BuiltIn;
  }
  /// @brief The clouds the inspector shows.
  SkyClouds clouds_shown(const sdk::Sky3D &value) const {
    const auto now = clouds_in(value);
    return now == SkyClouds::BuiltIn && choosing_shape ? SkyClouds::Shape : now;
  }
  /// @brief Switch the background. The other one's values stay.
  void set_background(sdk::Sky3D &value, SkyBackground to) {
    if(to == background(value)) return;
    if(to == SkyBackground::BuiltIn) {
      if(*value.picture) picture = value.picture;
      *value.picture = 0;
      choosing_picture = false;
    } else if(picture.empty()) choosing_picture = true;
    else sdk::set_text(value.picture, picture);
  }
  /// @brief Switch the clouds. Over a picture, None only turns them off there.
  void set_clouds(sdk::Sky3D &value, SkyClouds to) {
    if(to == clouds_shown(value)) return;
    const bool over_picture = *value.picture;
    choosing_shape = false;
    if(to == SkyClouds::None) {
      if(over_picture) value.picture_clouds = false;
      else {
        clouds = value.clouds;
        value.clouds = 0;
      }
      return;
    }
    if(over_picture) value.picture_clouds = true;
    if(!(value.clouds > 0)) value.clouds = clouds > 0 ? clouds : sdk::Sky3D{}.clouds;
    if(to == SkyClouds::BuiltIn) {
      if(*value.cloud_picture) cloud_picture = value.cloud_picture;
      *value.cloud_picture = 0;
    } else if(!*value.cloud_picture) {
      if(cloud_picture.empty()) choosing_shape = true;
      else sdk::set_text(value.cloud_picture, cloud_picture);
    }
  }
  /// @brief Write a preset's fields. It uses the built-in background and clouds; a picture and a shape are taken
  /// out, and remembered. `enabled`, the sunset direction, the day length and the light stay.
  void apply(sdk::Sky3D &value, const SkyPreset &preset) {
    set_background(value, SkyBackground::BuiltIn);
    if(*value.cloud_picture) cloud_picture = value.cloud_picture;
    *value.cloud_picture = 0;
    choosing_shape = false;
    each_preset_field(value, preset, [](auto &field, auto wanted) { field = wanted; });
  }

private:
  static SkyClouds clouds_in(const sdk::Sky3D &value) {
    if(!(value.clouds > 0) || (*value.picture && !value.picture_clouds)) return SkyClouds::None;
    return *value.cloud_picture ? SkyClouds::Shape : SkyClouds::BuiltIn;
  }

public:
  /// @brief Visit every field a preset decides, with the value it wants.
  template<class Sky, class Visit> static void each_preset_field(Sky &value, const SkyPreset &preset, Visit &&visit) {
    const auto color = [&](auto &r, auto &g, auto &b, sdk::Color3D wanted) {
      visit(r, uint32_t(wanted.r));
      visit(g, uint32_t(wanted.g));
      visit(b, uint32_t(wanted.b));
    };
    visit(value.time, preset.time);
    color(value.sky_r, value.sky_g, value.sky_b, preset.sky);
    color(value.horizon_r, value.horizon_g, value.horizon_b, preset.horizon);
    color(value.ground_r, value.ground_g, value.ground_b, preset.ground);
    visit(value.clouds, preset.clouds);
    // Without clouds the rest of their fields changes nothing, so it is left alone.
    if(!(preset.clouds > 0)) return;
    visit(value.cloud_speed, preset.speed);
    visit(value.cloud_softness, preset.softness);
    visit(value.cloud_detail, preset.detail);
    visit(value.cloud_size, preset.size);
    color(value.cloud_r, value.cloud_g, value.cloud_b, preset.cloud);
    color(value.cloud_shade_r, value.cloud_shade_g, value.cloud_shade_b, preset.shade);
  }
};

/// @brief The preset a sky looks like.
/// @param value The sky.
/// @return Its place in sky_presets, or -1 for a look of the author's own.
inline int matching_sky_preset(const sdk::Sky3D &value) {
  if(*value.picture) return -1;
  for(int i = 0; i < sky_preset_count; ++i) {
    bool same = !(sky_presets[i].clouds > 0) || !*value.cloud_picture;
    SkyChoices::each_preset_field(value, sky_presets[i], [&](const auto &field, auto wanted) { same = same && field == wanted; });
    if(same) return i;
  }
  return -1;
}
}
