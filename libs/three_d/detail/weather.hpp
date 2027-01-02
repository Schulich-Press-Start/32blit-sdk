#pragma once

#include "effect_view.hpp"

namespace sdk::effects {

// Rain and snow without stored particles. Drop i is a fixed random place in a box that repeats through
// the whole world and falls with the clock, so drops stay where they are when the camera moves.

inline constexpr int max_drops = 640;
inline constexpr float weather_box_x = 9, weather_box_y = 7, weather_box_z = 9;
// Snow falls in a smaller box: flakes farther away are single pixels that nobody sees, and the same number
// of them nearby looks twice as dense.
inline constexpr float snow_box_scale = 0.78f;
// Nothing is drawn closer to the camera than this.
inline constexpr float nearest_drop = 0.3f;

// A drop on the screen: a line for rain, a small dot for snow.
struct Drop {
  // First and last row.
  int16_t top, bottom;
  // Rain: the faint end it starts from. Snow: its left column and top row.
  int16_t x, y;
  uint16_t depth;
  // Opacity of snow out of 64.
  uint8_t weight;
  // Width of a snowflake in pixels; 0 is rain.
  uint8_t size;
  // Rain takes this many steps of one pixel, up or down if it is `steep` and sideways if not.
  int16_t steps;
  int8_t direction;
  bool steep;
  // Movement along the other axis and growth of the opacity per step, 65536 for 1.
  int32_t slope;
  uint32_t brighter;
};

struct PreparedWeather {
  int count = 0;
  Drop drops[max_drops];
  uint16_t high = 0, middle = 0, low = 0;
};

namespace weather_detail {
// Positions are turns of the box as 32-bit fractions, so wrapping around it is free.
struct Falling {
  Vec3D velocity;
  uint32_t moved_x, moved_y, moved_z;
};
// The box around a place: its low corner in the world and in turns.
struct Box {
  Vec3D size, low;
  uint32_t x, y, z;
  Box(Vec3D center, Vec3D box) noexcept
    : size(box), low{center.x - box.x * 0.5f, center.y - box.y * 0.5f, center.z - box.z * 0.5f},
      x(turns(low.x / box.x)), y(turns(low.y / box.y)), z(turns(low.z / box.z)) {}
};
// Rounds down, for values above -16384.
inline int floor_pixel(float value) noexcept { return int(value + 16384.0f) - 16384; }

inline uint32_t scramble(uint32_t h) noexcept {
  h = (h ^ h >> 16) * 0x45d9f3bu;
  h = (h ^ h >> 16) * 0x45d9f3bu;
  return h ^ h >> 16;
}
}

// Four speeds, so the drops do not fall as one sheet.
struct WeatherMotion {
  static constexpr int speeds = 4;
  weather_detail::Falling group[speeds];
  float sway = 0;
  bool snow = false;
  // Everything below is measured for rain and multiplied by this.
  float scale = 1;
  Vec3D size{};

  void set(const Weather3DValue &weather) noexcept {
    snow = weather.kind == WeatherKind3D::Snow;
    scale = snow ? snow_box_scale : 1.0f;
    size = {weather_box_x * scale, weather_box_y * scale, weather_box_z * scale};
    for(int i = 0; i < speeds; ++i) {
      const float fall = snow ? 0.75f + 0.17f * float(i) : 8.5f + 0.9f * float(i);
      group[i].velocity = {weather.wind_x, -fall, weather.wind_z};
      const auto moved = [&](float speed, float length) { return turns(float(std::fmod(double(speed) * weather.time / double(length), 1.0))); };
      group[i].moved_x = moved(weather.wind_x, size.x);
      group[i].moved_y = moved(-fall, size.y);
      group[i].moved_z = moved(weather.wind_z, size.z);
    }
    constexpr float sway_seconds = 5;
    sway = float(std::fmod(weather.time, double(sway_seconds))) / sway_seconds;
  }

  // The repetition of drop `index` that lies in the box.
  Vec3D place(int index, const weather_detail::Box &box) const noexcept {
    const uint32_t a = weather_detail::scramble(uint32_t(index) * 2u + 1u), b = weather_detail::scramble(a + 0x9e3779b9u);
    const auto &moving = group[index % speeds];
    uint32_t x = (a << 16) + moving.moved_x, z = (b << 16) + moving.moved_z;
    const uint32_t y = (a & 0xffff0000u) + moving.moved_y;
    if(snow) {
      // A parabola per half turn is close enough to a sine. Returns a part of the box, out of 2^32.
      const auto wave = [](float turn, float part) {
        turn -= float(int(turn));
        const float t = turn < 0.5f ? turn * 4.0f - 1.0f : 3.0f - turn * 4.0f;
        return uint32_t(int32_t(t * (1.5f - 0.5f * t * t) * part * 4294967296.0f));
      };
      const float phase = float(b >> 16) * (1.0f / 65536.0f);
      x += wave(sway + phase, 0.16f / size.x);
      z += wave(sway + phase * 7.0f + 0.25f, 0.12f / size.z);
    }
    constexpr float one = 1.0f / 4294967296.0f;
    return {box.low.x + float(x - box.x) * (box.size.x * one), box.low.y + float(y - box.y) * (box.size.y * one),
            box.low.z + float(z - box.z) * (box.size.z * one)};
  }
};

inline void prepare_weather(const Weather3DValue &weather, const View &view, RedBits red, PreparedWeather &out) noexcept {
  out.count = 0;
  const uint16_t color = plain_color(channels(weather.color, red));
  out.high = color >> 11;
  out.middle = color >> 5 & 63;
  out.low = color & 31;
  WeatherMotion motion;
  motion.set(weather);
  const int wanted = int(unit(weather.amount) * float(max_drops) + 0.5f);
  // Most of the box lies in front of the camera, but not below it, where the ground would hide the drops.
  const float ahead = 3.6f * motion.scale, farthest = 7.8f * motion.scale, fading = 5.0f * motion.scale;
  constexpr float rain_length = 0.5f, flake = 0.046f;
  const Vec3D center{view.eye.x + view.forward.x * ahead, view.eye.y + std::max(view.forward.y * ahead, -1.0f), view.eye.z + view.forward.z * ahead};
  const float limit_x = view.center_x / view.focal_x, limit_y = view.center_y / view.focal_y;
  // A streak's low end can lie this far outside a side of the view while its high end is still inside.
  const float margin_x = rain_length * std::sqrt(1.0f + limit_x * limit_x), margin_y = rain_length * std::sqrt(1.0f + limit_y * limit_y);
  const float depth_scale = depth_numerator * view.near_plane;
  Vec3D streak[WeatherMotion::speeds];
  for(int i = 0; i < WeatherMotion::speeds; ++i) {
    const Vec3D v = motion.group[i].velocity;
    const float part = -rain_length / length(v);
    streak[i] = view.turn({v.x * part, v.y * part, v.z * part});
  }
  constexpr float fade_in = 1.0f / (1.1f - nearest_drop);
  const auto ease = [](float t) { t = unit(t); return t * t * (3.0f - 2.0f * t); };
  const float fade_out = 1.0f / (farthest - fading);
  const weather_detail::Box box(center, motion.size);
  for(int i = 0; i < wanted; ++i) {
    const Vec3D world = motion.place(i, box);
    const Vec3D offset{world.x - view.eye.x, world.y - view.eye.y, world.z - view.eye.z};
    Vec3D low;
    low.z = view.forward.x * offset.x + view.forward.y * offset.y + view.forward.z * offset.z;
    if(low.z < nearest_drop || low.z > farthest) continue;
    low.x = view.right.x * offset.x + view.right.y * offset.y + view.right.z * offset.z;
    low.y = view.up.x * offset.x + view.up.y * offset.y + view.up.z * offset.z;
    if(std::fabs(low.x) > low.z * limit_x + margin_x || std::fabs(low.y) > low.z * limit_y + margin_y) continue;
    const float inverse = 1.0f / low.z;
    // Fades in from the camera and out toward the far side of the box, where drops enter and leave it.
    const float strength = ease((low.z - nearest_drop) * fade_in) * (1.0f - ease((low.z - fading) * fade_out));
    const auto pixel = [](float pixels) { return weather_detail::floor_pixel(std::clamp(pixels, -9000.0f, 9000.0f)); };
    Drop &drop = out.drops[out.count];
    drop.depth = uint16_t(std::min(depth_scale * inverse, depth_numerator));
    const int x1 = pixel(view.column(low.x, inverse)), y1 = pixel(view.row(low.y, inverse));
    int left, right;
    if(motion.snow) {
      const float pixels = flake * view.focal_y * inverse;
      const int size = std::clamp(int(pixels + 0.5f), 1, 4);
      drop.size = uint8_t(size);
      drop.weight = uint8_t(strength * std::clamp(pixels * 60.0f, 36.0f, 60.0f));
      if(!drop.weight) continue;
      left = x1 - size / 2;
      right = left + size - 1;
      drop.x = int16_t(left);
      drop.y = drop.top = int16_t(y1 - size / 2);
      drop.bottom = int16_t(drop.top + size - 1);
    } else {
      const Vec3D tail = streak[i % WeatherMotion::speeds];
      const float high_z = low.z + tail.z;
      if(high_z < nearest_drop) continue;
      const uint32_t weight = uint32_t(strength * 50.0f);
      if(!weight) continue;
      const float high_inverse = 1.0f / high_z;
      const int x0 = pixel(view.column(low.x + tail.x, high_inverse)), y0 = pixel(view.row(low.y + tail.y, high_inverse));
      // One pixel per step along the longer side, so nothing is blended twice.
      const int dx = x1 - x0, dy = y1 - y0, wide = std::abs(dx), tall = std::abs(dy), steps = std::max(wide, tall);
      drop.size = 0;
      drop.weight = uint8_t(weight);
      drop.steep = tall == steps;
      drop.direction = (drop.steep ? dy : dx) < 0 ? -1 : 1;
      drop.steps = int16_t(steps);
      drop.slope = (drop.steep ? dx : dy) * 65536 / std::max(steps, 1);
      drop.brighter = weight * 65536u / uint32_t(steps + 1);
      drop.x = int16_t(x0);
      drop.y = int16_t(y0);
      drop.top = int16_t(std::min(y0, y1));
      drop.bottom = int16_t(std::max(y0, y1));
      left = std::min(x0, x1);
      right = std::max(x0, x1);
    }
    if(drop.bottom >= 0 && drop.top < view.height && right >= 0 && left < view.width) ++out.count;
  }
}

// For a flat camera, whose distances on the screen are not those of the lens the drops fall through: they fall in
// front of everything.
inline void bring_to_front(PreparedWeather &weather) noexcept {
  for(int i = 0; i < weather.count; ++i) weather.drops[i].depth = uint16_t(depth_numerator);
}

// Draws the drops in front of what is there. The band's depth may also be the keys of a warped frame,
// which are depth + 1: pass key_offset 1 for those.
inline void draw_weather(const Band &band, const PreparedWeather &weather, uint16_t key_offset = 0) noexcept {
  // Red and blue are far enough apart to be blended together.
  const uint32_t outer = uint32_t(weather.high) << 11 | weather.low, middle = uint32_t(weather.middle) << 5;
  const auto blend = [&](uint16_t &target, uint32_t weight) {
    const uint32_t pixel = target, keep = 64 - weight;
    target = uint16_t((((pixel & 0xf81fu) * keep + outer * weight + 0x10020u) >> 6 & 0xf81fu) |
                      (((pixel & 0x07e0u) * keep + middle * weight + 0x400u) >> 6 & 0x07e0u));
  };
  const int last_row = band.first_row + band.rows - 1;
  for(int i = 0; i < weather.count; ++i) {
    const Drop &drop = weather.drops[i];
    if(drop.top > last_row || drop.bottom < band.first_row) continue;
    const uint32_t key = uint32_t(drop.depth) + key_offset;
    if(drop.size) {
      const int size = drop.size;
      for(int y = std::max(int(drop.top), band.first_row); y <= std::min(int(drop.bottom), last_row); ++y) {
        // Big flakes have faint corners, which makes them round.
        const bool edge = size > 2 && (y == drop.top || y == drop.bottom);
        const size_t row = size_t(y - band.first_row);
        for(int x = std::max(int(drop.x), 0); x < std::min(drop.x + size, band.width); ++x) {
          const bool corner = edge && (x == drop.x || x == drop.x + size - 1);
          if(band.depth[row * band.depth_stride + size_t(x)] < key) blend(band.pixels[row * band.pixel_stride + size_t(x)], corner ? drop.weight / 3u : drop.weight);
        }
      }
      continue;
    }
    if(drop.steep) {
      const bool down = drop.direction > 0;
      const int first = std::max(down ? band.first_row - drop.y : drop.y - last_row, 0);
      const int last = std::min(down ? last_row - drop.y : drop.y - band.first_row, int(drop.steps));
      const size_t row = size_t(drop.y + drop.direction * first - band.first_row);
      const ptrdiff_t pixel_step = down ? ptrdiff_t(band.pixel_stride) : -ptrdiff_t(band.pixel_stride);
      const ptrdiff_t depth_step = down ? ptrdiff_t(band.depth_stride) : -ptrdiff_t(band.depth_stride);
      ptrdiff_t pixel = ptrdiff_t(row * band.pixel_stride), deep = ptrdiff_t(row * band.depth_stride);
      int32_t x = drop.x * 65536 + drop.slope * first + 32768;
      uint32_t weight = drop.brighter * uint32_t(first + 1);
      for(int step = first; step <= last; ++step, x += drop.slope, weight += drop.brighter, pixel += pixel_step, deep += depth_step) {
        const unsigned column = unsigned(x >> 16);
        if(column < unsigned(band.width) && band.depth[deep + ptrdiff_t(column)] < key) blend(band.pixels[pixel + ptrdiff_t(column)], weight >> 16);
      }
      continue;
    }
    int32_t y = drop.y * 65536 + 32768;
    uint32_t weight = drop.brighter;
    for(int step = 0; step <= drop.steps; ++step, y += drop.slope, weight += drop.brighter) {
      const unsigned column = unsigned(drop.x + drop.direction * step), row = unsigned((y >> 16) - band.first_row);
      if(column >= unsigned(band.width) || row >= unsigned(band.rows) || band.depth[row * band.depth_stride + column] >= key) continue;
      blend(band.pixels[row * band.pixel_stride + column], weight >> 16);
    }
  }
}

}
