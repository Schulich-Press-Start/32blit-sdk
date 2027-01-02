#pragma once
#include "three_d.hpp"

#include <cstddef>

/// @file environment_3d.hpp
/// @brief Sky, fog, weather and water of one 3D frame, already resolved to world units and final colours.
///
/// Scene components describe what an author wants; these values describe what one frame draws. Every
/// clock is a number in here, so equal values always draw equal pictures.

namespace sdk {

/// @brief A sky with a sun or moon, stars and drifting clouds.
struct Sky3DValue {
  /// @brief Draw the sky instead of the renderer's clear colour.
  bool enabled = false;
  /// @brief Colour straight up.
  Color3D top{40, 104, 206};
  /// @brief Colour about 15 degrees above the horizon.
  Color3D middle{94, 160, 232};
  /// @brief Colour at the horizon; fog that matches the sky uses it too.
  Color3D horizon{184, 214, 238};
  /// @brief Colour below the horizon, where no mesh covers it.
  Color3D ground{104, 112, 120};
  /// @brief Unit direction toward the sun.
  Vec3D sun{0, 1, 0};
  /// @brief Colour of the sun's disc and halo.
  Color3D sun_color{255, 246, 224};
  /// @brief Brightness of the disc and halo, from 0 to 1.
  float sun_strength = 1;
  /// @brief Radius of the sun's halo in degrees.
  float halo_degrees = 16;
  /// @brief Unit direction toward the moon.
  Vec3D moon{0, -1, 0};
  /// @brief Brightness of the moon, from 0 to 1.
  float moon_strength = 0;
  /// @brief Brightness of the stars, from 0 to 1.
  float stars = 0;
  /// @brief Colour of thin, lit cloud.
  Color3D cloud_light{255, 255, 255};
  /// @brief Colour of thick cloud; soft clouds only go about half the way to it.
  Color3D cloud_shadow{186, 198, 216};
  /// @brief How much of the sky is cloudy, from 0 to 1; 0 skips the whole pass.
  float clouds = 0;
  /// @brief Position of the clouds in turns, from 0 to 1. The sky at 1 equals the sky at 0, so a clock can wrap.
  float cloud_phase = 0;
  /// @brief How soft the clouds' edges are, from 0, a cartoon with one lit and one shaded tone, to 1.
  float cloud_softness = 1;
  /// @brief How much small detail the clouds have, from 0 to 1.
  float cloud_detail = .5f;
  /// @brief Size of the clouds, from 0.1 to 4. The pattern repeats sooner when they are small.
  float cloud_size = 1;
  /// @brief The clouds' shape from Renderer3D::create_cloud_shape(), or empty for the built-in one.
  Texture3D cloud_shape{};
  /// @brief Strength of the lens flare drawn by the presenter, from 0 to 1.
  float lens_flare = 0;
  /// @brief A painted sky from Renderer3D::create_sky_picture(), or empty. It is drawn instead of the gradient,
  /// sun, moon and stars, with the clouds over it; the colours above still reach fog and water, and the sun the
  /// lens flare.
  Texture3D picture{};
  /// @brief How far the picture is turned, in turns from 0 to 1; more turns it to the left.
  float picture_turn = 0;
  /// @brief Blend neighbouring pixels of the picture instead of showing them as squares.
  bool picture_smooth = false;
};

/// @brief Fog that thickens with the distance from the camera.
struct Fog3DValue {
  /// @brief Draw the fog.
  bool enabled = false;
  /// @brief View distance where fog begins, in world units.
  float start = 10;
  /// @brief View distance where fog hides everything, in world units.
  float end = 40;
  /// @brief Colour of the fog; the caller puts the sky's horizon colour here when they should match.
  Color3D color{150, 165, 180};
  /// @brief Skip meshes that lie completely past `end`.
  bool skip_hidden = false;
};

/// @brief Which kind of weather falls.
enum class WeatherKind3D : uint32_t { Rain = 0, Snow = 1 };

/// @brief Rain or snow around the camera.
struct Weather3DValue {
  /// @brief Draw the weather.
  bool enabled = false;
  /// @brief Rain or snow.
  WeatherKind3D kind = WeatherKind3D::Rain;
  /// @brief How many drops fall, from 0 to 1.
  float amount = .5f;
  /// @brief Sideways wind along world x in metres per second.
  float wind_x = 0;
  /// @brief Sideways wind along world z in metres per second.
  float wind_z = 0;
  /// @brief Simulation time in seconds. Wide enough to keep drops smooth after days of play.
  double time = 0;
  /// @brief Colour of the drops in the current light.
  Color3D color{196, 210, 226};
};

/// @brief One level sheet of water that mirrors the sky and the sun.
struct Water3DValue {
  /// @brief Centre of the surface.
  Vec3D position{};
  /// @brief Rotation about the world y axis in radians.
  float yaw = 0;
  /// @brief Size along its own x axis in world units.
  float size_x = 4;
  /// @brief Size along its own z axis in world units.
  float size_z = 4;
  /// @brief An ellipse instead of a rectangle.
  bool round = false;
  /// @brief Colour of the water in the current light.
  Color3D color{54, 130, 163};
  /// @brief How much shows through the water, from 0 to 1.
  float clarity = .3f;
  /// @brief How much it mirrors the sky, from 0 to 1; always more at a flat viewing angle.
  float reflection = .6f;
  /// @brief How rough the surface is, from 0 to 1.
  float ripples = .5f;
  /// @brief Position of the ripples in turns, from 0 to 1. Ripples at 1 equal ripples at 0, so a clock can wrap.
  float phase = 0;
};

/// @brief Most water surfaces in one frame.
constexpr size_t max_water3d = 4;

/// @brief Everything around the scene in one frame.
struct Environment3DValue {
  /// @brief Sky, sun, stars and clouds.
  Sky3DValue sky{};
  /// @brief Distance fog.
  Fog3DValue fog{};
  /// @brief Rain or snow.
  Weather3DValue weather{};
  /// @brief Water surfaces; the first water_count entries are used.
  // No braces: GCC before 13.4 then refuses `{}` for the whole struct. Every member has a default anyway.
  Water3DValue water[max_water3d];
  /// @brief Used entries in water.
  uint8_t water_count = 0;
};

}
