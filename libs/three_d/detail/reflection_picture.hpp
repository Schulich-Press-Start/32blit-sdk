#pragma once

#include "BlitReflection.hpp"
#include "sky.hpp"
#include "sky_picture.hpp"

// The pictures shiny surfaces mirror, in the layout of reflection.hpp and with red in the high bits.
// Filling one allocates nothing, so a picture of the sky can follow the time of day.
namespace sdk::reflection_detail {

using effects::Channels;

// Columns share one place at the poles. Detail fades out on the way there, so a triangle around a pole
// shows one colour instead of half a turn of the surroundings. Sines of 40 and 65 degrees.
inline constexpr float fade_start = 0.643f, fade_end = 0.906f;

// Writes one row: `color(column)` for every column, drawn toward their average near the poles.
template<class Color>
inline void fill_row(uint16_t *pixels, int row, Color &&color) noexcept {
  Channels texels[picture_width], sum{0, 0, 0};
  for(int x = 0; x < picture_width; ++x) {
    const Channels &texel = texels[x] = color(x);
    sum.high += texel.high;
    sum.middle += texel.middle;
    sum.low += texel.low;
  }
  constexpr float share = 1.0f / float(picture_width);
  const Channels average{sum.high * share, sum.middle * share, sum.low * share};
  const float fade = effects::smooth(fade_start, fade_end, std::fabs(texel_direction(0, float(row)).y));
  for(int x = 0; x < picture_width; ++x) {
    const Channels mixed = effects::mix(texels[x], average, fade);
    // Half-strength dither hides the steps of wide soft areas without showing a pattern when enlarged.
    const uint32_t round = 16u + effects::bayer[row & 7][x & 7] / 2u;
    const auto level = [round](float value, float top) { return uint32_t(std::clamp(value, 0.0f, 255.0f) * (top * 64.0f / 255.0f)) + round; };
    const auto cap = [](uint32_t value, uint32_t top) { return std::min(value, top * 64u + 63u); };
    pixels[x] = effects::pack64(cap(level(mixed.high, 31), 31), cap(level(mixed.middle, 63), 63), cap(level(mixed.low, 31), 31));
  }
}

// How bright a photo studio looks in one direction, 0 to 1: a soft ceiling light, two bright panels on
// opposite sides, a dark line just below the horizon and a floor that gets lighter toward the feet.
// Strong steps at the horizon are what makes metal look like metal. Walls and floor also change around
// the object, so flat faces that point different ways get different colours and flash as they turn.
inline float studio_light(Direction to) noexcept {
  using effects::smooth;
  const float flat = std::sqrt(to.x * to.x + to.z * to.z) + 1e-6f, x = to.x / flat, z = to.z / flat;
  // The cosine of three times the angle around, moved so that no axis meets a symmetric pair.
  const float a = x * 0.94f + z * 0.34f, wave = 0.5f + 0.5f * a * (4.0f * a * a - 3.0f);
  if(to.y < 0) {
    const float below = -to.y;
    return 0.05f + (0.10f + 0.34f * wave) * smooth(0.0f, 0.30f, below) + 0.16f * smooth(0.30f, 0.85f, below);
  }
  float light = 0.84f - 0.20f * wave - 0.34f * smooth(0.02f, 0.42f, to.y) + 0.50f * smooth(0.60f, 0.88f, to.y);
  // A panel's direction, how narrow it is along the horizon, and how bright.
  constexpr struct { float x, z, width, strength; } panels[] = {{0.80f, 0.60f, 0.90f, 0.60f}, {-0.92f, -0.39f, 0.95f, 0.45f}};
  const float upright = smooth(0.06f, 0.12f, to.y) * (1.0f - smooth(0.52f, 0.60f, to.y));
  for(const auto &panel : panels)
    light += panel.strength * upright * smooth(panel.width - 0.03f, panel.width + 0.02f, x * panel.x + z * panel.z);
  return std::clamp(light, 0.0f, 1.0f);
}

// A metal's colours from its darkest to its brightest reflection, evenly spaced.
struct MetalRamp {
  Color3D step[4];
};
inline constexpr MetalRamp metal_ramps[] = {
  // Chrome, gold, copper, dark steel: in the order of ReflectionLook3D.
  {{{18, 20, 26}, {104, 112, 124}, {186, 196, 208}, {255, 255, 255}}},
  {{{58, 28, 6}, {164, 98, 16}, {240, 186, 62}, {255, 246, 190}}},
  {{{46, 14, 8}, {150, 66, 36}, {228, 132, 88}, {255, 224, 196}}},
  {{{8, 9, 13}, {44, 50, 60}, {98, 108, 124}, {206, 220, 238}}}};

inline void fill_look(ReflectionLook3D look, uint16_t *pixels) noexcept {
  Channels ramp[4];
  for(int i = 0; i < 4; ++i) ramp[i] = effects::channels(metal_ramps[uint32_t(look) - uint32_t(ReflectionLook3D::Chrome)].step[i], effects::RedBits::High);
  for(int y = 0; y < picture_height; ++y)
    fill_row(pixels + size_t(y) * picture_width, y, [&](int x) {
      const float at = studio_light(texel_direction(float(x), float(y))) * 3.0f;
      const int step = std::min(int(at), 2);
      return effects::mix(ramp[step], ramp[step + 1], at - float(step));
    });
}

// The sky's gradient, and a broad glow where the sun is. Clouds and stars are too fine to recognize.
inline void fill_sky_picture(const Sky3DValue &sky, uint16_t *pixels) noexcept {
  const Channels glow = effects::channels(sky.sun_color, effects::RedBits::High);
  // Cosines of 24 and 8 degrees from the sun.
  constexpr float outer = 0.9135f, inner = 0.9903f;
  for(int y = 0; y < picture_height; ++y) {
    const Channels row = effects::sky_color(sky, texel_direction(0, float(y)).y, effects::RedBits::High);
    fill_row(pixels + size_t(y) * picture_width, y, [&](int x) {
      const Direction to = texel_direction(float(x), float(y));
      const float near = to.x * sky.sun.x + to.y * sky.sun.y + to.z * sky.sun.z;
      return near > outer && to.y > 0 ? effects::mix(row, glow, sky.sun_strength * effects::smooth(outer, inner, near)) : row;
    });
  }
}
// A painted sky. A texel's column only depends on the picture's column and its row on the picture's row, so
// this is quick enough to repeat while the sky turns. Paints rows [first, end).
inline void fill_painted_sky(const effects::SkyPicture &sky, uint16_t *pixels, int first = 0, int end = picture_height) noexcept {
  constexpr int samples = 4;
  const auto offset = [](int i) { return (float(i) + 0.5f) / float(samples) - 0.5f; };
  uint16_t columns[picture_width * samples];
  for(int i = 0; i < picture_width * samples; ++i) {
    const Direction to = texel_direction(float(i / samples) + offset(i % samples), float(picture_height) * 0.5f);
    columns[i] = uint16_t((effects::turns(0.5f + effects::arc_turns(to.x, -to.z)) + sky.turn) >> (32 - sky.shift));
  }
  for(int y = first; y < end; ++y) {
    const uint16_t *lines[samples];
    for(int i = 0; i < samples; ++i) {
      const float up = texel_direction(0, float(y) + offset(i)).y;
      const float row = (0.25f - effects::arc_turns(up, std::sqrt(std::max(1.0f - up * up, 0.0f)))) * float(1 << sky.shift);
      lines[i] = sky.pixels + (size_t(std::clamp(int(row), 0, sky.rows - 1)) << sky.shift);
    }
    fill_row(pixels + size_t(y) * picture_width, y, [&](int x) {
      uint32_t high = 0, middle = 0, low = 0;
      for(const uint16_t *line : lines)
        for(int i = 0; i < samples; ++i) {
          const uint32_t pixel = line[columns[x * samples + i]];
          high += pixel >> 11;
          middle += pixel >> 5 & 63;
          low += pixel & 31;
        }
      constexpr float share = 255.0f / float(samples * samples);
      return Channels{float(high) * (share / 31.0f), float(middle) * (share / 63.0f), float(low) * (share / 31.0f)};
    });
  }
}
// Whether two skies show the same painted picture, and how far apart they are turned, in turns.
inline bool same_painting(const Sky3DValue &a, const Sky3DValue &b) noexcept {
  const auto &p = a.picture.value, &q = b.picture.value;
  return p.generation && p.owner == q.owner && p.slot == q.slot && p.generation == q.generation;
}
inline float turned_apart(float a, float b) noexcept {
  const float turned = std::fabs(a - b);
  return std::min(turned, 1.0f - turned);
}
// A turning picture is repainted this many rows at a time. Rows painted up to eight frames apart sit side by
// side, so a turn of more than `jump` between two calls, in turns, repaints everything at once.
inline constexpr int rows_at_once = 8;
inline constexpr float jump = 3.0f / 360.0f;
// What these two read; small movements of the sun are not worth a new picture.
inline bool same_sky_picture(const Sky3DValue &a, const Sky3DValue &b) noexcept {
  const auto same = [](Color3D p, Color3D q) { return p.r == q.r && p.g == q.g && p.b == q.b; };
  // The cosine of one and a half degrees.
  constexpr float still = 0.99966f;
  if(same_painting(a, b)) return turned_apart(a.picture_turn, b.picture_turn) < 1.5f / 360.0f;
  if(a.picture || b.picture) return false;
  return same(a.top, b.top) && same(a.middle, b.middle) && same(a.horizon, b.horizon) && same(a.ground, b.ground) &&
    same(a.sun_color, b.sun_color) && a.sun_strength == b.sun_strength && a.sun.x * b.sun.x + a.sun.y * b.sun.y + a.sun.z * b.sun.z > still;
}

// A panorama: as wide as a full turn, with -Z in the middle and +X to the right of it, from straight up
// to straight down. Each texel averages the part of the image it covers, which also softens it.
inline void fill_panorama(const Texture3DView &image, uint16_t *pixels) noexcept {
  constexpr float turn = 1.0f / 6.2831853f;
  constexpr int samples = 4;
  for(int y = 0; y < picture_height; ++y)
    fill_row(pixels + size_t(y) * picture_width, y, [&](int x) {
      Channels sum{0, 0, 0};
      for(int i = 0; i < samples * samples; ++i) {
        const float across = (float(i % samples) + 0.5f) / float(samples) - 0.5f, down = (float(i / samples) + 0.5f) / float(samples) - 0.5f;
        const Direction to = texel_direction(float(x) + across, float(y) + down);
        const float u = 0.5f + std::atan2(to.x, -to.z) * turn, v = 0.5f - std::asin(to.y) * (2.0f * turn);
        const int column = std::clamp(int(u * float(image.width)), 0, image.width - 1);
        const int line = std::clamp(int(v * float(image.height)), 0, image.height - 1);
        const uint16_t pixel = image.pixels[size_t(line) * image.width + size_t(column)];
        sum.high += float(pixel & 31);
        sum.middle += float(pixel >> 5 & 63);
        sum.low += float(pixel >> 11);
      }
      constexpr float share = 255.0f / float(samples * samples);
      return Channels{sum.high * (share / 31.0f), sum.middle * (share / 63.0f), sum.low * (share / 31.0f)};
    });
}

}
