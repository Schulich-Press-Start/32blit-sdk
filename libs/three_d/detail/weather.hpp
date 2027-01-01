#pragma once

#include "effect_view.hpp"

namespace sdk::effects {

// Rain and snow without stored particles. Drop i is a fixed random place in a box that repeats through
// the whole world and falls with the clock, so drops stay where they are when the camera moves.

inline constexpr int max_drops = 640;
inline constexpr float weather_box_x = 9, weather_box_y = 7, weather_box_z = 9;
// Nothing is drawn closer to the camera than this.
inline constexpr float nearest_drop = 0.3f;

// A drop on the screen: a line for rain, a small dot for snow.
struct Drop {
  // Pixels. Rain goes from its faint upper end to its bright lower end.
  int16_t x0, y0, x1, y1;
  uint16_t depth;
  // Opacity out of 64.
  uint8_t weight;
  // Width of a snowflake in pixels; 0 is rain.
  uint8_t size;
};

struct PreparedWeather {
  int count = 0;
  Drop drops[max_drops];
  uint16_t high = 0, middle = 0, low = 0;
};

namespace weather_detail {
struct Falling {
  Vec3D velocity;
  // How far drops have fallen, inside one box.
  Vec3D moved;
};
inline float wrap(float value, float size) noexcept { return value - size * std::floor(value / size); }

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

  void set(const Weather3DValue &weather) noexcept {
    snow = weather.kind == WeatherKind3D::Snow;
    for(int i = 0; i < speeds; ++i) {
      const float fall = snow ? 0.75f + 0.17f * float(i) : 8.5f + 0.9f * float(i);
      group[i].velocity = {weather.wind_x, -fall, weather.wind_z};
      const auto moved = [&](float speed, float size) { return float(std::fmod(double(speed) * weather.time, double(size))); };
      group[i].moved = {moved(weather.wind_x, weather_box_x), moved(-fall, weather_box_y), moved(weather.wind_z, weather_box_z)};
    }
    constexpr float sway_seconds = 5;
    sway = float(std::fmod(weather.time, double(sway_seconds))) / sway_seconds;
  }

  // The repetition of drop `index` that lies in the box around `center`.
  Vec3D place(int index, Vec3D center) const noexcept {
    const uint32_t a = weather_detail::scramble(uint32_t(index) * 2u + 1u), b = weather_detail::scramble(a + 0x9e3779b9u);
    constexpr float one = 1.0f / 65536.0f;
    const auto &moving = group[index % speeds];
    Vec3D start{float(a & 0xffff) * one * weather_box_x + moving.moved.x, float(a >> 16) * one * weather_box_y + moving.moved.y,
                float(b & 0xffff) * one * weather_box_z + moving.moved.z};
    if(snow) {
      // A parabola per half turn is close enough to a sine.
      const auto wave = [](float turn) {
        turn -= std::floor(turn);
        const float t = turn < 0.5f ? turn * 4.0f - 1.0f : 3.0f - turn * 4.0f;
        return t * (1.5f - 0.5f * t * t);
      };
      const float phase = float(b >> 16) * one;
      start.x += 0.16f * wave(sway + phase);
      start.z += 0.12f * wave(sway + phase * 7.0f + 0.25f);
    }
    const auto nearest = [](float value, float middle, float size) {
      const float low = middle - size * 0.5f;
      return low + weather_detail::wrap(value - low, size);
    };
    return {nearest(start.x, center.x, weather_box_x), nearest(start.y, center.y, weather_box_y), nearest(start.z, center.z, weather_box_z)};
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
  constexpr float ahead = 3.6f, rain_length = 0.5f, flake = 0.036f;
  const Vec3D center{view.eye.x + view.forward.x * ahead, view.eye.y + std::max(view.forward.y * ahead, -1.0f), view.eye.z + view.forward.z * ahead};
  const float limit_x = view.center_x / view.focal_x, limit_y = view.center_y / view.focal_y;
  const float depth_scale = depth_numerator * view.near_plane;
  Vec3D streak[WeatherMotion::speeds];
  for(int i = 0; i < WeatherMotion::speeds; ++i) {
    const Vec3D v = motion.group[i].velocity;
    const float part = -rain_length / length(v);
    streak[i] = view.turn({v.x * part, v.y * part, v.z * part});
  }
  for(int i = 0; i < wanted; ++i) {
    const Vec3D world = motion.place(i, center);
    const Vec3D low = view.turn({world.x - view.eye.x, world.y - view.eye.y, world.z - view.eye.z});
    if(low.z < nearest_drop || std::fabs(low.x) > low.z * limit_x + 0.4f || std::fabs(low.y) > low.z * limit_y + 0.4f) continue;
    const float inverse = 1.0f / low.z;
    // Fades in from the camera and out toward the far side of the box, where drops enter and leave it.
    const float strength = smooth(nearest_drop, 1.1f, low.z) * (1.0f - smooth(5.0f, 7.8f, low.z));
    const auto pixel = [](float pixels) { return int16_t(std::floor(std::clamp(pixels, -9000.0f, 9000.0f))); };
    Drop &drop = out.drops[out.count];
    drop.depth = uint16_t(std::min(depth_scale * inverse, depth_numerator));
    drop.x1 = pixel(view.column(low.x, inverse));
    drop.y1 = pixel(view.row(low.y, inverse));
    if(motion.snow) {
      const float pixels = flake * view.focal_y * inverse;
      drop.size = uint8_t(std::clamp(int(pixels + 0.5f), 1, 4));
      drop.weight = uint8_t(strength * std::clamp(pixels * 60.0f, 26.0f, 60.0f));
      drop.x0 = drop.x1;
      drop.y0 = drop.y1;
    } else {
      const Vec3D tail = streak[i % WeatherMotion::speeds];
      const Vec3D high{low.x + tail.x, low.y + tail.y, low.z + tail.z};
      if(high.z < nearest_drop) continue;
      drop.size = 0;
      drop.weight = uint8_t(strength * 50.0f);
      drop.x0 = pixel(view.column(high.x, 1.0f / high.z));
      drop.y0 = pixel(view.row(high.y, 1.0f / high.z));
    }
    if(drop.weight) ++out.count;
  }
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
  for(int i = 0; i < weather.count; ++i) {
    const Drop &drop = weather.drops[i];
    const uint32_t key = uint32_t(drop.depth) + key_offset;
    const int last_row = band.first_row + band.rows - 1;
    if(drop.size) {
      const int size = drop.size, left = drop.x1 - size / 2, top = drop.y1 - size / 2;
      for(int y = std::max(top, band.first_row); y <= std::min(top + size - 1, last_row); ++y) {
        // Big flakes have no corners.
        const int inset = size > 2 && (y == top || y == top + size - 1) ? 1 : 0;
        const size_t row = size_t(y - band.first_row);
        for(int x = std::max(left + inset, 0); x < std::min(left + size - inset, band.width); ++x)
          if(band.depth[row * band.depth_stride + size_t(x)] < key) blend(band.pixels[row * band.pixel_stride + size_t(x)], drop.weight);
      }
      continue;
    }
    // One pixel per step along the longer side, so nothing is blended twice.
    const int dx = drop.x1 - drop.x0, dy = drop.y1 - drop.y0, steps = std::max({std::abs(dx), std::abs(dy), 1});
    int first = 0, last = steps;
    if(std::abs(dy) == steps) {
      const int top = band.first_row - drop.y0, bottom = last_row - drop.y0;
      first = std::max(dy > 0 ? top : -bottom, 0);
      last = std::min(dy > 0 ? bottom : -top, steps);
    } else if(std::max(drop.y0, drop.y1) < band.first_row || std::min(drop.y0, drop.y1) > last_row) {
      continue;
    }
    const int32_t step_x = dx * 65536 / steps, step_y = dy * 65536 / steps;
    const uint32_t brighter = uint32_t(drop.weight) * 65536u / uint32_t(steps + 1);
    int32_t x = step_x * first + 32768, y = step_y * first + 32768;
    uint32_t weight = brighter * uint32_t(first + 1);
    for(int step = first; step <= last; ++step, x += step_x, y += step_y, weight += brighter) {
      const unsigned column = unsigned(drop.x0 + (x >> 16)), row = unsigned(drop.y0 + (y >> 16) - band.first_row);
      if(column >= unsigned(band.width) || row >= unsigned(band.rows) || band.depth[row * band.depth_stride + column] >= key) continue;
      blend(band.pixels[row * band.pixel_stride + column], weight >> 16);
    }
  }
}

}
