#include "day_cycle_3d.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
using namespace sdk;

[[noreturn]] void fail(const char *expression, int line) {
  std::fprintf(stderr, "day_cycle_3d_test.cpp:%d: %s\n", line, expression);
  std::exit(1);
}
#define CHECK(x) do { if(!(x)) fail(#x, __LINE__); } while(false)

bool close(Color3D a, Color3D b, int most) {
  return std::abs(a.r - b.r) <= most && std::abs(a.g - b.g) <= most && std::abs(a.b - b.b) <= most;
}
bool close(Vec3D a, Vec3D b, float most) {
  return std::fabs(a.x - b.x) <= most && std::fabs(a.y - b.y) <= most && std::fabs(a.z - b.z) <= most;
}
bool close(float a, float b, float most) { return std::fabs(a - b) <= most; }

// Everything that can be seen. The light's direction counts as much as the light is strong.
void expect_small_step(const DayState3D &a, const DayState3D &b) {
  CHECK(close(a.sky.top, b.sky.top, 5) && close(a.sky.middle, b.sky.middle, 5) && close(a.sky.horizon, b.sky.horizon, 5));
  CHECK(close(a.sky.ground, b.sky.ground, 5) && close(a.sky.cloud_light, b.sky.cloud_light, 5) && close(a.sky.cloud_shadow, b.sky.cloud_shadow, 5));
  CHECK(close(a.fog, b.fog, 5) && close(a.tint, b.tint, 5));
  CHECK(close(a.sky.sun, b.sky.sun, .009f) && close(a.sky.moon, b.sky.moon, .009f));
  CHECK(close(a.sky.sun_strength, b.sky.sun_strength, .05f) && close(a.sky.moon_strength, b.sky.moon_strength, .05f));
  CHECK(close(a.sky.stars, b.sky.stars, .05f) && close(a.sky.halo_degrees, b.sky.halo_degrees, .5f));
  CHECK(close(a.ambient, b.ambient, .01f) && close(a.light_strength, b.light_strength, .05f) && close(a.shadow_strength, b.shadow_strength, .05f));
  const auto shining = [](const DayState3D &s) {
    return Vec3D{s.light_direction.x * s.light_strength, s.light_direction.y * s.light_strength, s.light_direction.z * s.light_strength};
  };
  CHECK(close(shining(a), shining(b), .05f));
  if(std::min(a.light_strength, b.light_strength) > 0) CHECK(close(a.light_color, b.light_color, 6));
}

void every_minute_is_a_small_step() {
  for(const float yaw : {0.0f, 24.0f, -200.0f})
    for(int minute = 0; minute < 24 * 60; ++minute)
      expect_small_step(day_state3d(float(minute) / 60, yaw), day_state3d(float(minute + 1) / 60, yaw));
  expect_small_step(day_state3d(23 + 59.0f / 60, 0), day_state3d(1.0f / 60, 0));
}

void light_is_never_low() {
  const float lowest = -std::sin((min_light_elevation3d - .01f) * 3.14159265f / 180);
  for(int minute = 0; minute < 24 * 60; ++minute) {
    const DayState3D state = day_state3d(float(minute) / 60, 24);
    const Vec3D d = state.light_direction;
    CHECK(d.y <= lowest);
    CHECK(close(d.x * d.x + d.y * d.y + d.z * d.z, 1, .001f));
    CHECK(state.ambient >= .5f && state.light_strength >= 0 && state.shadow_strength >= 0 && state.shadow_strength <= 1);
  }
}

void sun_sets_where_asked() {
  // 24 degrees left of -z.
  const DayState3D sunset = day_state3d(18, 24);
  CHECK(close(sunset.sky.sun, {-std::sin(24 * 3.14159265f / 180), 0, -std::cos(24 * 3.14159265f / 180)}, .001f));
  CHECK(close(day_state3d(12, 0).sky.sun.y, std::sin(60 * 3.14159265f / 180), .001f));
  CHECK(day_state3d(6, 24).sky.sun.z > .9f);
  CHECK(day_state3d(0, 0).sky.moon.y > .8f && day_state3d(0, 0).sky.sun_strength == 0 && day_state3d(12, 0).sky.stars == 0);
}

void hours_wrap_and_round() {
  const auto same = [](float a, float b) {
    const DayState3D x = day_state3d(a, 10), y = day_state3d(b, 10);
    return close(x.sky.top, y.sky.top, 0) && close(x.light_direction, y.light_direction, 0) && x.light_strength == y.light_strength;
  };
  CHECK(same(0, 24) && same(-1, 23) && same(25.5f, 1.5f));
  CHECK(same(9, 9.005f) && !same(9, 9.02f));
}

void tints_colour_the_sky_gradually() {
  const DayState3D noon = day_state3d(12, 0), night = day_state3d(0, 0);
  const auto tinted = [](DayState3D state, Color3D tint) {
    tint_sky3d(state, {tint, tint, tint, tint, tint});
    return state;
  };
  for(const DayState3D &day : {noon, night}) {
    const DayState3D white = tinted(day, {255, 255, 255}), almost = tinted(day, {253, 255, 254}), red = tinted(day, {255, 0, 0});
    const auto colors = [](const DayState3D &state) {
      const auto &sky = state.sky;
      return std::array<Color3D, 7>{sky.top, sky.middle, sky.horizon, sky.ground, sky.cloud_light, sky.cloud_shadow, state.fog};
    };
    for(size_t i = 0; i < 7; ++i) {
      CHECK(close(colors(white)[i], colors(day)[i], 0) && close(colors(almost)[i], colors(day)[i], 6));
      // A pure colour replaces the sky's own, as bright as that was.
      const Color3D own = colors(day)[i], now = colors(red)[i];
      CHECK(now.g == 0 && now.b == 0 && std::abs(int(now.r) - std::max({int(own.r), int(own.g), int(own.b)})) <= 1);
    }
    CHECK(close(red.light_color, day.light_color, 0) && close(red.tint, day.tint, 0));
  }
  CHECK(close(tinted(noon, {0, 0, 0}).sky.top, {0, 0, 0}, 0));
  CHECK(tinted(noon, {128, 128, 128}).sky.top.b < noon.sky.top.b);
}

void heavy_clouds_dim_the_sun() {
  const DayState3D clear = day_state3d(12, 0);
  DayState3D light = clear, heavy = clear;
  set_clouds3d(light, .4f);
  set_clouds3d(heavy, 1);
  CHECK(close(light.sky.top, clear.sky.top, 0) && light.sky.clouds == .4f && light.light_strength == clear.light_strength);
  CHECK(heavy.sky.sun_strength == 0 && heavy.light_strength < clear.light_strength && heavy.light_strength > 0);
  CHECK(heavy.sky.top.b - heavy.sky.top.r < 60 && close(heavy.fog, heavy.sky.horizon, 0));
}
}

int main() {
  every_minute_is_a_small_step();
  light_is_never_low();
  sun_sets_where_asked();
  hours_wrap_and_round();
  tints_colour_the_sky_gradually();
  heavy_clouds_dim_the_sun();
  std::puts("day cycle tests passed");
}
