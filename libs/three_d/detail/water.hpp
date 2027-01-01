#pragma once

#include "sky.hpp"

namespace sdk::effects {

// A level sheet of water that mirrors the sky and the sun, drawn after the meshes. On each screen row
// of a level camera the water has one depth, one viewing angle and one range of mirrored sky.

// Ripples drift this many turns per second at speed 1, and the tile spans this many metres.
inline constexpr float water_turns_per_second = 1.0f / 14.0f;
inline constexpr float water_tile_size = 1.4f;

// Columns [left, right) the water covers on one row.
struct WaterSpan {
  int16_t left = 0, right = 0;
};

struct PreparedWater {
  View view;
  // Rows [top, bottom) that have spans.
  int top = 0, bottom = 0;
  // Metres from the camera down to the surface.
  float below = 0;
  // Stored depth in units of 2^-15: at the middle of the first pixel, per column and per row.
  uint32_t depth = 0, depth_x = 0, depth_y = 0;
  float roughness = 0;
  uint32_t phase = 0;
  // What the surface looks like by the sine of the mirrored direction's elevation.
  static constexpr int levels = 128;
  struct Look {
    uint8_t high, middle, low, keep;
  };
  Look look[levels + 1];
  // The sun, or the moon at night, in the water: its direction, and its light in 1/64 channel levels.
  Vec3D sun{};
  uint16_t sun_high = 0, sun_middle = 0, sun_low = 0;
};

// Prepares the surface and one span per row of the view. Returns false when nothing of it can be
// seen, which includes a camera below the surface.
inline bool prepare_water(const Water3DValue &water, const Sky3DValue &sky, const View &view, RedBits red, WaterSpan *spans,
                          PreparedWater &out) noexcept {
  out.view = view;
  out.top = out.bottom = 0;
  out.below = view.eye.y - water.position.y;
  constexpr float flattest = 0.01f;
  if(!(out.below > flattest) || !(water.size_x > 0) || !(water.size_z > 0)) return false;

  // The outline in camera space, clipped at the near plane.
  constexpr int most = 16;
  Vec3D corner[most], polygon[most + 2];
  const int corners = water.round ? most : 4;
  const float cosine = std::cos(water.yaw), sine = std::sin(water.yaw);
  for(int i = 0; i < corners; ++i) {
    const float angle = (float(i) + 0.5f) * (6.2831853f / float(corners));
    const float reach = water.round ? 0.5f : 0.70710678f;
    const float x = std::cos(angle) * reach * water.size_x, z = std::sin(angle) * reach * water.size_z;
    corner[i] = view.turn({water.position.x + x * cosine + z * sine - view.eye.x, -out.below,
                           water.position.z - x * sine + z * cosine - view.eye.z});
  }
  int count = 0;
  for(int i = 0; i < corners; ++i) {
    const Vec3D &a = corner[i], &b = corner[i + 1 < corners ? i + 1 : 0];
    const float da = a.z - view.near_plane, db = b.z - view.near_plane;
    if(da >= 0) polygon[count++] = a;
    if((da >= 0) == (db >= 0)) continue;
    const float t = da / (da - db);
    polygon[count++] = {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, view.near_plane};
  }
  if(count < 3) return false;
  float highest = float(view.height), lowest = 0;
  for(int i = 0; i < count; ++i) {
    const float inverse = 1.0f / polygon[i].z;
    polygon[i] = {view.column(polygon[i].x, inverse), view.row(polygon[i].y, inverse), 0};
    highest = std::min(highest, polygon[i].y);
    lowest = std::max(lowest, polygon[i].y);
  }
  // Pixels are covered when their middle is inside.
  const auto first_middle = [](float position, int limit) { return int(std::ceil(std::clamp(position, 0.0f, float(limit)) - 0.5f)); };
  const int top = first_middle(highest, view.height), bottom = first_middle(lowest, view.height);
  if(top >= bottom) return false;
  out.top = top;
  out.bottom = bottom;
  for(int y = top; y < bottom; ++y) {
    const float middle = float(y) + 0.5f;
    float left = float(view.width), right = 0;
    for(int i = 0; i < count; ++i) {
      const Vec3D &a = polygon[i], &b = polygon[i + 1 < count ? i + 1 : 0];
      if((a.y <= middle) == (b.y <= middle)) continue;
      const float x = a.x + (middle - a.y) * ((b.x - a.x) / (b.y - a.y));
      left = std::min(left, x);
      right = std::max(right, x);
    }
    spans[y] = {int16_t(first_middle(left, view.width)), int16_t(first_middle(right, view.width))};
  }

  // A ray's downward slope over the camera's height is 1 / view depth, and it is linear on the screen.
  constexpr double depth_one = 32768;
  const double scale = double(depth_numerator) * double(view.near_plane) * depth_one / double(out.below);
  const auto fixed = [scale](float slope) { return uint32_t(int64_t(double(slope) * scale)); };
  out.depth = fixed(-view.ray(0, 0).y);
  out.depth_x = fixed(-view.right.y / view.focal_x);
  out.depth_y = fixed(view.up.y / view.focal_y);

  out.roughness = unit(water.ripples);
  out.phase = turns(water.phase);
  const Channels color = channels(water.color, red);
  const float mirror = unit(water.reflection), clear = unit(water.clarity);
  for(int i = 0; i <= PreparedWater::levels; ++i) {
    const float height = float(i) / float(PreparedWater::levels), flat = 1.0f - height;
    // A flat viewing angle mirrors more, as real water does.
    const float fresnel = flat * flat * flat * flat, share = mirror + (1.0f - mirror) * mirror * fresnel;
    const float cover = share + (1.0f - share) * (1.0f - clear);
    const Channels seen = mix(color, sky_color(sky, height, red), share / std::max(cover, 0.001f));
    BlendSteps step;
    step.set(0, seen, cover);
    out.look[i] = {step.high[0], step.middle[0], step.low[0], step.keep[0]};
  }

  const bool day = sky.sun.y > -0.03f;
  out.sun = day ? sky.sun : sky.moon;
  const float strength = day ? sky.sun_strength : sky.moon_strength * 0.45f;
  const float flat = std::sqrt(out.sun.x * out.sun.x + out.sun.z * out.sun.z);
  const float light = sky.enabled && out.sun.y > -0.03f && flat > 0.02f ? unit(strength) * (0.35f + 0.65f * mirror) : 0;
  const Channels sun = channels(day ? sky.sun_color : moon_color, red);
  const auto level = [light](float value, float most_light) { return uint16_t(value * light * (most_light * 256.0f / 255.0f)); };
  out.sun_high = level(sun.high, 31);
  out.sun_middle = level(sun.middle, 63);
  out.sun_low = level(sun.low, 31);
  return true;
}

// Everything that is the same along one row of water.
struct WaterRow {
  FieldRow field;
  FieldSteps steps;
  BlendSteps colors;
  uint32_t depth = 0, depth_x = 0;
  // Glitter: where the ripples rise above `sparkle`, which grows by `narrow` per pixel away from the sun.
  bool glitter = false;
  int16_t sun_column = 0, reach = 0;
  int16_t sparkle = 0, narrow = 0;
  uint16_t sun_high = 0, sun_middle = 0, sun_low = 0;
};

// Returns false for a row that looks along the surface or above it.
inline bool set_water_row(const PreparedWater &water, int y, WaterRow &out) noexcept {
  const View &view = water.view;
  const Vec3D ray = view.ray(-0.5f, float(y)), middle = view.ray(view.center_x - 0.5f, float(y));
  constexpr float flattest = 0.0005f;
  if(!(middle.y < -flattest)) return false;
  const float reach = -water.below / middle.y, scale = reach / water_tile_size, across = scale / view.focal_x;
  out.field.u = turns((view.eye.x + ray.x * reach) / water_tile_size) + water.phase;
  out.field.v = turns((view.eye.z + ray.z * reach) / water_tile_size);
  out.field.step_u = turns(view.right.x * across * 8);
  out.field.step_v = turns(view.right.z * across * 8);
  out.field.fine = 2;
  out.field.fine_u = water.phase * uint32_t(-3);
  out.field.fine_v = water.phase;
  out.field.fine_weight = 128;
  out.steps.set(8000, 24600);
  out.depth = water.depth + water.depth_y * uint32_t(y);
  out.depth_x = water.depth_x;

  // Ripples smaller than a row average out.
  const float texels = scale * reach / (view.focal_y * water.below) * float(NoiseTile::size);
  const float visible = 1.0f / (1.0f + 0.1f * texels);
  const float height = -middle.y / length(middle);
  const float tilt = water.roughness * visible * (0.16f + 0.7f * height);
  constexpr float levels = float(PreparedWater::levels);
  for(int i = 0; i < 16; ++i) {
    // A ripple can turn the mirrored direction below the horizon; it then meets the next ripple and goes up.
    const float mirrored = std::fabs(height + (float(i) - 7.5f) * (1.0f / 7.5f) * tilt);
    const auto &look = water.look[int(std::min(mirrored, 1.0f) * levels + 0.5f)];
    out.colors.high[i] = look.high;
    out.colors.middle[i] = look.middle;
    out.colors.low[i] = look.low;
    out.colors.keep[i] = look.keep;
  }

  out.glitter = false;
  if(!(water.sun_high | water.sun_middle | water.sun_low)) return true;
  // The column where this row looks straight toward or away from the sun's compass direction.
  const auto turn = [&](Vec3D v) { return v.x * water.sun.z - v.z * water.sun.x; };
  const float sideways = turn(view.right) / view.focal_x;
  if(std::fabs(sideways) < 1e-7f) return true;
  const float column = -turn(ray) / sideways;
  const Vec3D toward = view.ray(column - 0.5f, float(y));
  if(toward.x * water.sun.x + toward.z * water.sun.z <= 0) return true;
  const float spread = 0.07f + 0.34f * water.roughness;
  const float away = (-toward.y / length(toward) - std::max(water.sun.y, 0.0f)) / spread;
  const float strength = 1.0f / (1.0f + away * away * away * away);
  const float wide = view.focal_x * (0.05f + 0.16f * water.roughness) * (0.5f + 0.5f * strength);
  if(strength < 0.06f || column < -wide || column > float(view.width) + wide) return true;
  out.glitter = true;
  out.sun_column = int16_t(column);
  out.reach = int16_t(wide);
  // Flat water shows the whole disc, rough water only its steepest sparks, and fewer of them farther away.
  const float lowest = 6500.0f + 12500.0f * water.roughness + 9000.0f * (1.0f - strength);
  out.sparkle = int16_t(lowest);
  out.narrow = int16_t(std::min((32000.0f - lowest) / wide, 2000.0f));
  const uint32_t part = uint32_t((0.4f + 0.6f * strength) * 256.0f);
  out.sun_high = uint16_t(water.sun_high * part >> 8);
  out.sun_middle = uint16_t(water.sun_middle * part >> 8);
  out.sun_low = uint16_t(water.sun_low * part >> 8);
  return true;
}

inline void water_pixels(uint16_t *pixels, uint16_t *depth, int begin, int end, const uint16_t *dither, const NoiseTile &tile,
                         const WaterRow &row) noexcept {
  int32_t left = 0, right = 0;
  for(int x = begin; x < end; ++x) {
    if(x == begin || !(x & 7)) {
      left = row.field.at(tile, x >> 3);
      right = row.field.at(tile, (x >> 3) + 1);
    }
    const uint16_t surface = uint16_t(std::clamp<int32_t>(int32_t(row.depth + row.depth_x * uint32_t(x)) >> 15, 0, 32766));
    if(surface <= depth[x]) continue;
    depth[x] = surface;
    const int32_t value = between(left, right, x & 7);
    const uint32_t round = dither[x & 7], step = FieldSteps::step(row.steps.level(value), round), pixel = pixels[x], keep = row.colors.keep[step];
    uint32_t high = (pixel >> 11) * keep + row.colors.high[step] * 16u + round;
    uint32_t middle = (pixel >> 5 & 63) * keep + row.colors.middle[step] * 16u + round;
    uint32_t low = (pixel & 31) * keep + row.colors.low[step] * 16u + round;
    const int away = std::abs(x - row.sun_column);
    if(row.glitter && away < row.reach) {
      const int32_t spark = std::clamp<int32_t>((value - row.sparkle - away * row.narrow) * 4, 0, 32767);
      high = std::min<uint32_t>(high + uint32_t(high_product(spark, row.sun_high) >> 2), 31u * 64 + 63);
      middle = std::min<uint32_t>(middle + uint32_t(high_product(spark, row.sun_middle) >> 2), 63u * 64 + 63);
      low = std::min<uint32_t>(low + uint32_t(high_product(spark, row.sun_low) >> 2), 31u * 64 + 63);
    }
    pixels[x] = pack64(high, middle, low);
  }
}

#if BLIT3D_EFFECTS_NEON
// Whole groups of eight columns from `begin`, a multiple of eight; only columns in [left, right) change.
inline void water_groups(uint16_t *pixels, uint16_t *depth, int begin, int end, const WaterSpan &span, const uint16_t *dither,
                         const NoiseTile &tile, const WaterRow &row) noexcept {
  static constexpr int16_t column_values[lanes] = {0, 1, 2, 3, 4, 5, 6, 7};
  const int16x8_t columns = vld1q_s16(column_values), ramp = field_lanes(), zero = vdupq_n_s16(0);
  const FieldStepsNeon scale(row.steps);
  const uint8x8x2_t colors_high = load_steps(row.colors.high), colors_middle = load_steps(row.colors.middle);
  const uint8x8x2_t colors_low = load_steps(row.colors.low), colors_keep = load_steps(row.colors.keep);
  const uint16x8_t round = vld1q_u16(dither);
  const uint8x8_t step_round = vshrn_n_u16(round, 2);
  const int32x4_t depth_low = vmulq_n_s32(vmovl_s16(vget_low_s16(columns)), int32_t(row.depth_x));
  const int32x4_t depth_high = vmulq_n_s32(vmovl_s16(vget_high_s16(columns)), int32_t(row.depth_x));
  int known = -1;
  int32_t right = 0;
  for(int x = begin; x < end; x += lanes) {
    const int32x4_t start = vdupq_n_s32(int32_t(row.depth + row.depth_x * uint32_t(x)));
    const int16x8_t deep = vcombine_s16(vqshrn_n_s32(vaddq_s32(start, depth_low), 15), vqshrn_n_s32(vaddq_s32(start, depth_high), 15));
    const uint16x8_t surface = vreinterpretq_u16_s16(vminq_s16(vmaxq_s16(deep, zero), vdupq_n_s16(32766)));
    const uint16x8_t stored = vld1q_u16(depth + x);
    uint16x8_t shown = vcgtq_u16(surface, stored);
    const int16x8_t column = vaddq_s16(columns, vdupq_n_s16(int16_t(x)));
    if(x < span.left || x + lanes > span.right)
      shown = vandq_u16(shown, vandq_u16(vcgeq_s16(column, vdupq_n_s16(span.left)), vcltq_s16(column, vdupq_n_s16(span.right))));
    if(none(shown)) continue;
    vst1q_u16(depth + x, vbslq_u16(shown, surface, stored));
    const int group = x >> 3;
    const int32_t left = known == group ? right : row.field.at(tile, group);
    right = row.field.at(tile, group + 1);
    known = group + 1;
    const int16x8_t value = between(left, right, ramp);
    const uint8x8_t step = FieldStepsNeon::step(scale.level(value), step_round);
    const uint16x8_t pixel = vld1q_u16(pixels + x);
    const uint8x8_t keep = vtbl2_u8(colors_keep, step);
    const auto sum = [&](uint8x8x2_t part, uint8x8_t old) {
      return vaddq_u16(vmlal_u8(vshll_n_u8(vtbl2_u8(part, step), 4), old, keep), round);
    };
    uint16x8_t high = sum(colors_high, vshr_n_u8(vshrn_n_u16(pixel, 8), 3));
    uint16x8_t middle = sum(colors_middle, vand_u8(vshrn_n_u16(pixel, 5), vdup_n_u8(63)));
    uint16x8_t low = sum(colors_low, vand_u8(vmovn_u16(pixel), vdup_n_u8(31)));
    if(row.glitter && x + lanes > row.sun_column - row.reach && x < row.sun_column + row.reach) {
      const int16x8_t away = vabdq_s16(column, vdupq_n_s16(row.sun_column));
      // `away` times `narrow` stays below 2^15 inside the reach.
      const int16x8_t limit = vaddq_s16(vdupq_n_s16(row.sparkle), vmulq_n_s16(away, row.narrow));
      int16x8_t spark = vmaxq_s16(vqshlq_n_s16(vqsubq_s16(value, limit), 2), zero);
      spark = vandq_s16(spark, vreinterpretq_s16_u16(vcltq_s16(away, vdupq_n_s16(row.reach))));
      const auto light = [&](uint16_t color) { return vreinterpretq_u16_s16(vshrq_n_s16(vqdmulhq_n_s16(spark, int16_t(color)), 2)); };
      high = vminq_u16(vaddq_u16(high, light(row.sun_high)), vdupq_n_u16(31 * 64 + 63));
      middle = vminq_u16(vaddq_u16(middle, light(row.sun_middle)), vdupq_n_u16(63 * 64 + 63));
      low = vminq_u16(vaddq_u16(low, light(row.sun_low)), vdupq_n_u16(31 * 64 + 63));
    }
    vst1q_u16(pixels + x, vbslq_u16(shown, pack64(high, middle, low), pixel));
  }
}
#endif

// Tests against the band's depth and writes it, so fog, rain and the lens flare see the surface.
inline void draw_water(const Band &band, const PreparedWater &water, const WaterSpan *spans, const NoiseTile &tile) noexcept {
  const int top = std::max(water.top, band.first_row), bottom = std::min(water.bottom, band.first_row + band.rows);
  WaterRow row;
  for(int y = top; y < bottom; ++y) {
    const WaterSpan span = spans[y];
    if(span.left >= span.right || !set_water_row(water, y, row)) continue;
    uint16_t *pixels = band.pixels + size_t(y - band.first_row) * band.pixel_stride;
    uint16_t *depth = band.depth + size_t(y - band.first_row) * band.depth_stride;
    int x = span.left;
#if BLIT3D_EFFECTS_NEON
    const int whole = std::min((span.right + 7) & ~7, band.width & ~7);
    if((x & ~7) < whole) {
      water_groups(pixels, depth, x & ~7, whole, span, bayer[y & 7], tile, row);
      x = std::max(x, whole);
    }
#endif
    water_pixels(pixels, depth, x, span.right, bayer[y & 7], tile, row);
  }
}

}
