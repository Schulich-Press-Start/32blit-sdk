#pragma once
#include "environment_3d.hpp"

/// @file day_cycle_3d.hpp
/// @brief What a time of day looks like: the sky, and the light that belongs to it.

namespace sdk {

/// @brief The lowest the sunlight or moonlight ever shines from, in degrees above the horizon. The sun's
/// disc goes lower; without this limit a shadow at sunset would be about ten times as long as its caster is tall.
constexpr float min_light_elevation3d = 25;

/// @brief Sky and light at one time of day.
struct DayState3D {
  /// @brief Sky colours, sun, moon and stars. set_clouds3d() adds clouds; the caller adds cloud_phase and lens_flare.
  Sky3DValue sky{};
  /// @brief Unit direction the light travels, for Renderer3D::set_directional_light. Always downward.
  Vec3D light_direction{0, -1, 0};
  /// @brief Colour of the sunlight or moonlight.
  Color3D light_color{};
  /// @brief Multiplies the author's light intensity; 0 for a moment between sun and moon.
  float light_strength = 1;
  /// @brief Multiplies the author's ambient level; never below 0.5, so a night stays playable.
  float ambient = 1;
  /// @brief Multiplies the author's shadow opacity; shadows fade out around sunset and sunrise.
  float shadow_strength = 1;
  /// @brief Fog that matches the horizon.
  Color3D fog{};
  /// @brief How things without lighting of their own look now, such as rain and water: multiply their colour by it.
  Color3D tint{};
};

/// @brief Sky and light for a time of day. The sun rises at 6, is 60 degrees high at 12 and sets at 18.
/// The time is rounded to whole minutes (a quarter of a degree), because each new light direction
/// makes the renderer project every shadow again.
/// @param hours Time of day in hours; any finite value, wrapped to 0 to 24.
/// @param sunset_yaw Direction the sun sets in, in degrees about y: 0 is -z, positive turns left.
/// @return The state; a minute changes every value only a little, also across midnight.
DayState3D day_state3d(float hours, float sunset_yaw) noexcept;

/// @brief The author's own colours for the sky. White changes nothing.
struct SkyTints3D {
  /// @brief Upper sky.
  Color3D sky{};
  /// @brief Horizon, and the fog that matches it.
  Color3D horizon{};
  /// @brief Clouds.
  Color3D clouds{};
  /// @brief The thick, shaded parts of clouds, after the clouds' own tint.
  Color3D cloud_shade{};
  /// @brief Below the horizon.
  Color3D ground{};
};

/// @brief Colour the sky. A strong tint replaces the sky's own colour, a pale one only shifts it, and a dark one
/// darkens it; the time of day still decides how bright it is. The light keeps its colour.
/// @param state A state from day_state3d(), before set_clouds3d().
/// @param tints The colours.
void tint_sky3d(DayState3D &state, const SkyTints3D &tints) noexcept;

/// @brief Cover the sky with clouds. Above about half cover the sky turns grey, the sun and its shadows fade and
/// the fog follows, so heavy rain does not fall from a blue sky.
/// @param state A state from day_state3d(); call this once per state.
/// @param clouds How much of the sky is cloudy, from 0 to 1.
void set_clouds3d(DayState3D &state, float clouds) noexcept;

/// @brief A colour as seen under DayState3D::tint.
/// @param color The colour in full daylight.
/// @param tint The tint.
/// @return The product of both.
inline Color3D tinted3d(Color3D color, Color3D tint) noexcept {
  const auto part = [](unsigned a, unsigned b) { return uint8_t((a * b + 127) / 255); };
  return {part(color.r, tint.r), part(color.g, tint.g), part(color.b, tint.b)};
}

}
