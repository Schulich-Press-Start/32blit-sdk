#include "day_cycle_3d.hpp"

#include <algorithm>
#include <cmath>

namespace sdk {
namespace {
struct Key {
  // Height of the sun in degrees.
  float elevation;
  Color3D top, middle, horizon, ground, cloud_light, cloud_shadow, light, tint;
  float ambient;
};

constexpr Key night{-16, {6, 9, 28}, {13, 20, 50}, {30, 42, 78}, {9, 12, 24}, {52, 62, 98}, {20, 26, 50}, {150, 176, 236}, {92, 108, 156}, .5f};
constexpr Key morning{20, {54, 116, 210}, {116, 172, 228}, {202, 218, 228}, {108, 112, 112}, {255, 250, 242}, {178, 190, 208}, {255, 242, 220}, {250, 246, 240}, .96f};
constexpr Key noon{60, {38, 100, 204}, {92, 158, 232}, {182, 212, 238}, {104, 112, 120}, {255, 255, 255}, {186, 198, 216}, {255, 250, 240}, {255, 255, 255}, 1};
constexpr int key_count = 6;
constexpr Key dusk[key_count] = {
  night,
  {-6, {20, 26, 72}, {74, 60, 114}, {196, 98, 84}, {34, 28, 46}, {158, 92, 110}, {54, 46, 86}, {255, 120, 70}, {116, 98, 134}, .56f},
  {0, {44, 56, 124}, {186, 106, 118}, {255, 140, 62}, {78, 50, 52}, {255, 164, 112}, {122, 76, 112}, {255, 150, 84}, {206, 158, 140}, .7f},
  {7, {62, 100, 176}, {190, 166, 172}, {255, 200, 124}, {108, 88, 76}, {255, 222, 178}, {164, 134, 150}, {255, 198, 136}, {242, 216, 190}, .84f},
  morning,
  noon};
// Dawn is paler and pinker than dusk.
constexpr Key dawn[key_count] = {
  night,
  {-6, {22, 32, 78}, {70, 72, 124}, {178, 112, 120}, {30, 30, 48}, {140, 98, 128}, {52, 52, 92}, {255, 140, 110}, {106, 102, 142}, .56f},
  {0, {54, 78, 146}, {170, 132, 160}, {255, 168, 128}, {72, 58, 64}, {255, 188, 170}, {120, 96, 136}, {255, 176, 130}, {200, 172, 168}, .7f},
  {7, {64, 112, 190}, {168, 176, 204}, {250, 212, 176}, {104, 96, 92}, {255, 232, 212}, {164, 154, 176}, {255, 214, 172}, {236, 224, 214}, .84f},
  morning,
  noon};

Color3D blend(Color3D a, Color3D b, float t) noexcept {
  const auto part = [t](uint8_t from, uint8_t to) { return uint8_t(float(from) + (float(to) - float(from)) * t + 0.5f); };
  return {part(a.r, b.r), part(a.g, b.g), part(a.b, b.b)};
}
float between(float low, float high, float value) noexcept {
  const float t = std::clamp((value - low) / (high - low), 0.0f, 1.0f);
  return t * t * (3.0f - 2.0f * t);
}
}

DayState3D day_state3d(float hours, float sunset_yaw) noexcept {
  constexpr int minutes_per_day = 24 * 60;
  constexpr float pi = 3.14159265f, degrees = 180.0f / pi;
  int minute = int(std::lround(std::fmod(hours, 24.0f) * 60.0f)) % minutes_per_day;
  if(minute < 0) minute += minutes_per_day;

  // The sun's circle leans 30 degrees away from the zenith, to the left of the sunset.
  const float angle = float(minute - minutes_per_day / 2) * (2.0f * pi / float(minutes_per_day));
  const float yaw = std::fmod(sunset_yaw, 360.0f) / degrees;
  const float west_x = -std::sin(yaw), west_z = -std::cos(yaw), side_x = west_z, side_z = -west_x;
  constexpr float lean_sine = 0.5f, lean_cosine = 0.8660254f;
  const float west = std::sin(angle), high = std::cos(angle);
  const Vec3D sun{west_x * west + side_x * high * lean_sine, high * lean_cosine, west_z * west + side_z * high * lean_sine};
  const float elevation = std::asin(std::clamp(sun.y, -1.0f, 1.0f)) * degrees;

  const Key *keys = minute < minutes_per_day / 2 ? dawn : dusk;
  int i = 0;
  while(i < key_count - 2 && elevation > keys[i + 1].elevation) ++i;
  const Key &a = keys[i], &b = keys[i + 1];
  const float t = std::clamp((elevation - a.elevation) / (b.elevation - a.elevation), 0.0f, 1.0f);

  DayState3D state;
  auto &sky = state.sky;
  sky.enabled = true;
  sky.top = blend(a.top, b.top, t);
  sky.middle = blend(a.middle, b.middle, t);
  sky.horizon = blend(a.horizon, b.horizon, t);
  sky.ground = blend(a.ground, b.ground, t);
  sky.cloud_light = blend(a.cloud_light, b.cloud_light, t);
  sky.cloud_shadow = blend(a.cloud_shadow, b.cloud_shadow, t);
  sky.sun = sun;
  sky.sun_color = blend(a.light, b.light, t);
  sky.sun_strength = between(-7, 1, elevation);
  sky.halo_degrees = 16.0f + 14.0f * (1.0f - between(2, 25, elevation));
  sky.moon = {-sun.x, -sun.y, -sun.z};
  sky.moon_strength = between(-2, -12, elevation);
  sky.stars = between(-3, -14, elevation);

  // The sun gives way to the moon while both are weak, so the jump between them is never seen.
  const float sunlight = between(-3, 8, elevation), moonlight = 0.45f * between(-5, -14, elevation);
  const bool by_sun = elevation > -4;
  const Vec3D source = by_sun ? sun : sky.moon;
  constexpr float lowest_sine = 0.42261826f, lowest_cosine = 0.90630779f;
  Vec3D toward = source;
  if(source.y < lowest_sine) {
    const float flat = lowest_cosine / std::sqrt(source.x * source.x + source.z * source.z);
    toward = {source.x * flat, lowest_sine, source.z * flat};
  }
  state.light_direction = {-toward.x, -toward.y, -toward.z};
  state.light_color = by_sun ? sky.sun_color : night.light;
  state.light_strength = by_sun ? sunlight : moonlight;
  state.shadow_strength = by_sun ? between(0, 12, elevation) : 0.6f * between(-6, -14, elevation);
  state.ambient = a.ambient + (b.ambient - a.ambient) * t;
  state.fog = sky.horizon;
  state.tint = blend(a.tint, b.tint, t);
  return state;
}

void tint_sky3d(DayState3D &state, const SkyTints3D &tints) noexcept {
  const auto apply = [](Color3D &color, Color3D tint) {
    const int most = std::max({int(tint.r), int(tint.g), int(tint.b)}), least = std::min({int(tint.r), int(tint.g), int(tint.b)});
    if(least == 255) return;
    if(!most) {
      color = {0, 0, 0};
      return;
    }
    // A pale tint already shows clearly, and the change from white stays gradual.
    const float pale = float(least) / float(most), strength = 1.0f - pale * pale, shade = float(most) / 255.0f;
    const float bright = float(std::max({int(color.r), int(color.g), int(color.b)})) / float(most);
    const auto part = [&](uint8_t own, uint8_t wanted) {
      return uint8_t((float(own) + (float(wanted) * bright - float(own)) * strength) * shade + 0.5f);
    };
    color = {part(color.r, tint.r), part(color.g, tint.g), part(color.b, tint.b)};
  };
  auto &sky = state.sky;
  apply(sky.top, tints.sky);
  apply(sky.middle, tints.sky);
  apply(sky.horizon, tints.horizon);
  apply(sky.cloud_light, tints.clouds);
  apply(sky.cloud_shadow, tints.clouds);
  apply(sky.cloud_shadow, tints.cloud_shade);
  apply(sky.ground, tints.ground);
  state.fog = sky.horizon;
}

void set_clouds3d(DayState3D &state, float clouds) noexcept {
  auto &sky = state.sky;
  sky.clouds = std::clamp(clouds, 0.0f, 1.0f);
  const float grey = between(.5f, 1, sky.clouds);
  const Color3D overcast = blend(sky.cloud_shadow, sky.cloud_light, .25f);
  sky.top = blend(sky.top, sky.cloud_shadow, grey * .85f);
  sky.middle = blend(sky.middle, overcast, grey * .9f);
  sky.horizon = blend(sky.horizon, overcast, grey * .8f);
  sky.cloud_light = blend(sky.cloud_light, overcast, grey * .7f);
  sky.sun_strength *= 1.0f - grey;
  sky.moon_strength *= 1.0f - grey;
  sky.stars *= 1.0f - grey;
  state.fog = sky.horizon;
  state.light_strength *= 1.0f - .6f * grey;
  state.shadow_strength *= 1.0f - .8f * grey;
}

}
