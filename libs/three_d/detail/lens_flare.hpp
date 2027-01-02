#pragma once

#include "radial_glow.hpp"

namespace sdk::effects {

// Glare from looking at the sun, in two halves: whether the finished depth leaves the sun visible, and
// the ghosts drawn over the finished picture. Neither needs the other's buffers.

// Where the sun is on the rendered frame, guard band included.
struct FlareSun {
  float x = 0, y = 0, radius = 0;
  // False when the sun is behind the camera; then nothing below counts or draws.
  bool ahead = false;
};
inline constexpr int flare_points = 13;

inline FlareSun flare_sun(const View &view, Vec3D sun, float radius) noexcept {
  FlareSun result;
  result.ahead = view.project_direction(sun, result.x, result.y);
  result.radius = radius;
  return result;
}

// Which of 13 points on the disc this band shows, one bit each. A point belongs to one row, so the
// bits of all bands together say how much of the sun is free, whatever the number of bands. Depths up
// to `background` count as sky: 0 for stored depth, 1 for the keys of a warped frame.
inline uint16_t flare_visible(const uint16_t *depth, size_t stride, int width, int first_row, int rows, const FlareSun &sun,
                              uint16_t background = 0) noexcept {
  if(!sun.ahead) return 0;
  static constexpr float offset[flare_points][2] = {{0, 0},         {0.45f, 0},     {-0.45f, 0},     {0, 0.45f},     {0, -0.45f},
                                                    {0.9f, 0},      {-0.9f, 0},     {0, 0.9f},       {0, -0.9f},     {0.64f, 0.64f},
                                                    {-0.64f, 0.64f}, {0.64f, -0.64f}, {-0.64f, -0.64f}};
  uint16_t seen = 0;
  for(int i = 0; i < flare_points; ++i) {
    const float x = sun.x + offset[i][0] * sun.radius, y = sun.y + offset[i][1] * sun.radius - float(first_row);
    if(!(x >= 0 && y >= 0 && x < float(width) && y < float(rows))) continue;
    if(depth[size_t(y) * stride + size_t(x)] <= background) seen = uint16_t(seen | 1u << i);
  }
  return seen;
}
inline float flare_visibility(uint16_t seen) noexcept {
  int count = 0;
  for(; seen; seen &= uint16_t(seen - 1)) ++count;
  return float(count) / float(flare_points);
}

// The sun on the part of a frame that is shown. A guard band around it does not count, so a cropped and a
// warped frame agree; neither does the disc's part below the horizon, which the sky does not draw.
struct ShownSun {
  // In pixels of the shown picture.
  FlareSun sun;
  // The picture's columns, and its rows above the horizon.
  int width = 0, rows = 0;

  bool on_screen() const noexcept {
    return sun.ahead && sun.x + sun.radius > 0 && sun.y + sun.radius > 0 && sun.x - sun.radius < float(width) && sun.y - sun.radius < float(rows);
  }
};
// `frame` is the rendered view with its guard band, `radius` the disc's, as sun_radius() gives it.
inline ShownSun shown_sun(const View &frame, Vec3D sun, float radius, int guard_x, int guard_y) noexcept {
  ShownSun result;
  result.sun = flare_sun(frame, sun, radius);
  result.sun.x -= float(guard_x);
  result.sun.y -= float(guard_y);
  result.width = frame.width - 2 * guard_x;
  const int shown = frame.height - 2 * guard_y;
  // The lowest row whose middle still looks upward.
  float horizon = frame.forward.y > 0 ? float(shown) : 0;
  if(frame.up.y > 0.001f) horizon = std::floor(frame.center_y - 0.5f + frame.focal_y * frame.forward.y / frame.up.y) + 1.0f - float(guard_y);
  result.rows = int(std::clamp(horizon, 0.0f, float(shown)));
  return result;
}
// How many of the sun's points these rows leave free. `depth` is at the shown picture's first column;
// `first_row` counts from its first row and is negative in the guard band.
inline uint8_t free_sun_points(const uint16_t *depth, size_t stride, int first_row, int rows, const ShownSun &shown,
                               uint16_t background = 0) noexcept {
  const int top = std::max(first_row, 0), bottom = std::min(first_row + rows, shown.rows);
  if(top >= bottom) return 0;
  uint8_t count = 0;
  for(uint16_t seen = flare_visible(depth + size_t(top - first_row) * stride, stride, shown.width, top, bottom - top, shown.sun, background); seen;
      seen &= uint16_t(seen - 1)) ++count;
  return count;
}

struct PreparedFlare {
  static constexpr int ghost_count = 7;
  RadialGlow glow[ghost_count + 1];
};

// `sun` in pixels of the picture the flare is drawn on: subtract the guard band from flare_sun() first.
inline PreparedFlare prepare_flare(const FlareSun &sun, int width, int height, Color3D sun_color, float strength, RedBits red) noexcept {
  PreparedFlare flare;
  if(!sun.ahead || !(strength > 0)) return flare;
  struct Ghost {
    // Along the line from the sun through the middle of the picture: 0 is the sun, 1 the middle.
    float along, radius, strength;
    GlowShape shape;
    Color3D color;
  };
  // Layout and some values after Pip3D's LensFlare.cpp (MIT, Copyright (c) 2026 Pisppus).
  static constexpr Ghost ghosts[PreparedFlare::ghost_count] = {
    {0.46f, 0.030f, 0.80f, GlowShape::Ghost, {255, 214, 150}}, {0.72f, 0.062f, 0.45f, GlowShape::Ghost, {150, 210, 255}},
    {1.24f, 0.022f, 0.90f, GlowShape::Ghost, {190, 255, 214}}, {1.42f, 0.092f, 0.38f, GlowShape::Ghost, {255, 170, 120}},
    {1.66f, 0.040f, 0.65f, GlowShape::Ghost, {160, 190, 255}}, {1.98f, 0.150f, 0.42f, GlowShape::Ring, {255, 196, 160}},
    {2.20f, 0.070f, 0.45f, GlowShape::Ghost, {206, 160, 255}}};
  const float middle_x = float(width) * 0.5f, middle_y = float(height) * 0.5f, size = float(std::min(width, height));
  const float away_x = middle_x - sun.x, away_y = middle_y - sun.y;
  // Ghosts would pile up in the middle when the camera looks straight at the sun.
  const float apart = 0.35f + 0.65f * smooth(0, 0.3f * size, std::sqrt(away_x * away_x + away_y * away_y));
  const float power = unit(strength);
  const Channels light = channels(sun_color, red);
  flare.glow[0] = make_glow(GlowShape::Halo, sun.x, sun.y, size * 0.3f, size * 0.3f, light, power * 0.55f, width, height);
  for(int i = 0; i < PreparedFlare::ghost_count; ++i) {
    const Ghost &ghost = ghosts[i];
    flare.glow[i + 1] = make_glow(ghost.shape, sun.x + away_x * ghost.along, sun.y + away_y * ghost.along, ghost.radius * size,
                                  ghost.radius * size, mix(channels(ghost.color, red), light, 0.25f), power * ghost.strength * apart, width, height);
  }
  return flare;
}

// Over finished pixels, without depth. Draw it before the HUD.
inline void draw_flare(const Band &band, const PreparedFlare &flare) noexcept {
  Band picture = band;
  picture.depth = nullptr;
  for(const RadialGlow &glow : flare.glow) draw_glow(picture, glow);
}

}
