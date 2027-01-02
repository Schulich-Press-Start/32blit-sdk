#pragma once

#include "noise_field.hpp"
#include "radial_glow.hpp"

namespace sdk::effects {

// The sky is drawn in two steps around the scene: fill_sky() first, as the background, then draw_sky()
// adds stars, sun, moon and clouds to the pixels no mesh covered.

// Clouds drift this many turns per second at speed 1, and the tile spans this many cloud heights.
inline constexpr float cloud_turns_per_second = 1.0f / 400.0f;
inline constexpr float cloud_tile_heights = 4.6f;

// Sky colour by the sine of the elevation above the horizon.
inline Channels sky_color(const Sky3DValue &sky, float elevation_sine, RedBits red) noexcept {
  const Channels horizon = channels(sky.horizon, red), middle = channels(sky.middle, red);
  if(elevation_sine < 0) return mix(horizon, channels(sky.ground, red), smooth(0, 0.22f, -elevation_sine));
  constexpr float join = 0.26f;
  // Both parts arrive at the middle colour with about the same slope.
  if(elevation_sine < join) {
    const float t = elevation_sine / join;
    return mix(horizon, middle, t * (1.4f - 0.4f * t));
  }
  const float t = unit((elevation_sine - join) / (0.95f - join));
  return mix(middle, channels(sky.top, red), t * (2.0f - t));
}

// A row's colour, already dithered; it repeats every eight columns.
struct SkyRow {
  uint16_t pixels[8];
};
inline SkyRow dithered_row(const Channels &color, int row) noexcept {
  SkyRow result;
  const auto level = [](float value, float top) { return uint32_t(value * (top * 64.0f / 255.0f) + 0.01f); };
  const uint32_t high = level(color.high, 31), middle = level(color.middle, 63), low = level(color.low, 31);
  for(int i = 0; i < 8; ++i) {
    const uint32_t round = bayer[row & 7][i];
    result.pixels[i] = pack64(high + round, middle + round, low + round);
  }
  return result;
}

// A star or nothing more than one bright pixel.
struct Star {
  int16_t x, y;
  uint8_t level;
};

inline constexpr Color3D moon_color{196, 208, 236};

struct PreparedSky {
  static constexpr int star_count = 240;
  View view;
  RadialGlow halo, sun, moon_halo, moon;
  // Rows from here on are below the horizon.
  int horizon = 0;
  int stars = 0;
  Star star[star_count];
  uint16_t star_high = 0, star_middle = 0, star_low = 0;
  bool clouds = false;
  uint32_t cloud_phase = 0;
  FieldSteps cloud_steps;
  // The author's own shape, or null for the renderer's tile.
  const NoiseTile *cloud_shape = nullptr;
  uint32_t cloud_detail = 88;
  float cloud_heights = cloud_tile_heights;
  // Clouds with harder edges than usual turn opaque `edge_gain` / 16 times as fast, from this thickness on. The
  // hardest also get every row of their own, because pairs of rows would show as steps.
  bool sharp = false, own_rows = false;
  uint8_t edge_start = 0, edge_gain = 16;
  // Cloud colours from thin to thick, in channel levels.
  uint8_t cloud_high[16], cloud_middle[16], cloud_low[16];
};

// The radius of the sun's disc on the screen, which the lens flare also needs.
inline float sun_radius(const View &view) noexcept {
  constexpr float slope = 0.034f;
  return view.focal_y * slope;
}

// The gradient alone. `rows` has one entry per row of the view. Returns the first row below the horizon.
inline int prepare_sky_rows(const Sky3DValue &sky, const View &view, RedBits red, SkyRow *rows) noexcept {
  int horizon = 0;
  for(int y = 0; y < view.height; ++y) {
    const Vec3D ray = view.ray(view.center_x - 0.5f, float(y));
    const float elevation = ray.y / length(ray);
    rows[y] = dithered_row(sky_color(sky, elevation, red), y);
    if(elevation >= 0) horizon = y + 1;
  }
  return horizon;
}

// Nothing to draw when `sky.clouds` is 0.
inline void prepare_clouds(const Sky3DValue &sky, const View &view, RedBits red, PreparedSky &out) noexcept {
  out.view = view;
  out.clouds = sky.clouds > 0;
  if(!out.clouds) return;
  out.cloud_phase = turns(sky.cloud_phase);
  // The field gathers around its middle, so the useful thresholds do too.
  const float cover = unit(sky.clouds);
  const int32_t first = int32_t(32640.0f * (0.72f - 0.5f * cover));
  out.cloud_steps.set(first, first + 17000);
  const Channels light = channels(sky.cloud_light, red), shadow = channels(sky.cloud_shadow, red);
  // Hard clouds have two flat tones, and soft ones only hint at their shadow.
  const float hard = 1.0f - unit(sky.cloud_softness);
  const float shade = 0.55f + 0.45f * hard, lit = 0.15f + 0.4f * hard, shaded = 1.0f - 0.35f * hard;
  out.sharp = hard > 0;
  out.own_rows = hard > 0.5f;
  if(out.sharp) {
    // Narrows the soft edge around the place where it is half opaque.
    constexpr float most = 240.0f, half = 70.0f;
    const float wide = most - 224.0f * hard;
    out.edge_start = uint8_t(half * (1.0f - wide / most) + 0.5f);
    out.edge_gain = uint8_t(most * 16.0f / wide);
  }
  out.cloud_detail = uint32_t(unit(sky.cloud_detail) * 176.0f + 0.5f);
  out.cloud_heights = cloud_tile_heights * sky.cloud_size;
  for(int i = 0; i < 16; ++i) {
    const uint16_t color = plain_color(mix(light, shadow, shade * smooth(lit, shaded, float(i) / 15.0f)));
    out.cloud_high[i] = uint8_t(color >> 11);
    out.cloud_middle[i] = color >> 5 & 63;
    out.cloud_low[i] = color & 31;
  }
}

inline void prepare_sky(const Sky3DValue &sky, const View &view, RedBits red, SkyRow *rows, PreparedSky &out) noexcept {
  prepare_clouds(sky, view, red, out);
  out.horizon = prepare_sky_rows(sky, view, red, rows);

  const float disc = sun_radius(view);
  out.halo = out.sun = out.moon_halo = out.moon = {};
  float x, y;
  if(sky.sun_strength > 0 && view.project_direction(sky.sun, x, y)) {
    constexpr float radians = 3.14159265f / 180.0f;
    const Channels color = channels(sky.sun_color, red), white{255, 255, 255};
    const float wide = view.focal_y * std::tan(std::clamp(sky.halo_degrees, 1.0f, 60.0f) * radians);
    out.halo = make_glow(GlowShape::Halo, x, y, wide, wide, mix(color, white, 0.15f), sky.sun_strength * 0.85f, view.width, view.height);
    out.sun = make_glow(GlowShape::Disc, x, y, disc, disc, mix(color, white, 0.7f), sky.sun_strength, view.width, view.height);
  }
  if(sky.moon_strength > 0 && view.project_direction(sky.moon, x, y)) {
    const Channels light = channels(moon_color, red);
    out.moon_halo = make_glow(GlowShape::Halo, x, y, disc * 6, disc * 6, light, sky.moon_strength * 0.3f, view.width, view.height);
    out.moon = make_glow(GlowShape::Disc, x, y, disc * 0.8f, disc * 0.8f, light, sky.moon_strength * 0.9f, view.width, view.height);
  }

  out.stars = 0;
  if(sky.stars > 0) {
    const Channels color = channels({214, 224, 255}, red);
    const auto level = [](float value, float top) { return uint16_t(value * top * 64.0f / 255.0f); };
    out.star_high = level(color.high, 31);
    out.star_middle = level(color.middle, 63);
    out.star_low = level(color.low, 31);
    uint32_t seed = 0x2f6e2b1u;
    const auto next = [&seed] {
      seed ^= seed << 13;
      seed ^= seed >> 17;
      seed ^= seed << 5;
      return float(seed >> 8) * (1.0f / 16777216.0f);
    };
    for(int i = 0; i < PreparedSky::star_count; ++i) {
      const float height = next(), angle = next() * 6.2831853f, bright = next();
      const float flat = std::sqrt(1.0f - height * height);
      if(!view.project_direction({flat * std::cos(angle), height, flat * std::sin(angle)}, x, y)) continue;
      if(!(x >= 0 && y >= 0 && x < float(view.width) && y < float(view.height))) continue;
      const float shown = unit(sky.stars) * (0.3f + 0.7f * bright * bright * bright) * smooth(0.02f, 0.2f, height);
      out.star[out.stars++] = {int16_t(x), int16_t(y), uint8_t(shown * 64.0f)};
    }
  }
}

// The background, before any mesh.
inline void fill_sky(const Band &band, const SkyRow *rows) noexcept {
  uint16_t *pixels = band.pixels;
  for(int y = 0; y < band.rows; ++y, pixels += band.pixel_stride) {
    const SkyRow &row = rows[band.first_row + y];
    int x = 0;
    for(; x + 8 <= band.width; x += 8) std::memcpy(pixels + x, row.pixels, sizeof(row.pixels));
    for(; x < band.width; ++x) pixels[x] = row.pixels[x & 7];
  }
}

// Opacity rises quickly with the thickness and levels off without a visible edge. `fade` out of 255
// clears the clouds toward the horizon.
template<bool Sharp = false>
inline void cloud_pixels(uint16_t *pixels, const uint16_t *depth, int begin, int end, const uint16_t *dither, const NoiseTile &tile,
                         const FieldRow &field, const PreparedSky &sky, uint32_t fade) noexcept {
  const NoiseTile &shape = sky.cloud_shape ? *sky.cloud_shape : tile;
  int32_t left = 0, right = 0;
  for(int x = begin; x < end; ++x) {
    if(x == begin || !(x & 7)) {
      left = field.at(shape, tile, x >> 3);
      right = field.at(shape, tile, (x >> 3) + 1);
    }
    if(depth[x]) continue;
    const uint32_t thick = sky.cloud_steps.level(between(left, right, x & 7));
    uint32_t solid = thick;
    if constexpr(Sharp) solid = std::min<uint32_t>((std::max<uint32_t>(thick, sky.edge_start) - sky.edge_start) * sky.edge_gain >> 4, 240);
    const uint32_t thin = 240 - solid, dense = 225 - (thin * thin >> 8);
    const uint32_t cover = ((dense + (dense >> 4)) * fade) >> 8;
    const uint32_t step = FieldSteps::step(thick, dither[x & 7]), pixel = pixels[x], keep = 256 - cover, round = dither[x & 7] * 4u;
    const uint32_t high = (pixel >> 11) * keep + sky.cloud_high[step] * cover + round;
    const uint32_t middle = (pixel >> 5 & 63) * keep + sky.cloud_middle[step] * cover + round;
    const uint32_t low = (pixel & 31) * keep + sky.cloud_low[step] * cover + round;
    pixels[x] = uint16_t((high >> 8) << 11 | (middle >> 8) << 5 | low >> 8);
  }
}

#if BLIT3D_EFFECTS_NEON
// One or two rows that share the field; `row` counts from the band's first.
template<int Rows, bool Sharp>
inline void cloud_groups(const Band &band, int row, int end, const NoiseTile &tile, const FieldRow &field, const PreparedSky &sky, uint32_t fade) noexcept {
  const NoiseTile &shape = sky.cloud_shape ? *sky.cloud_shape : tile;
  const FieldStepsNeon scale(sky.cloud_steps);
  const uint8x8x2_t colors_high = load_steps(sky.cloud_high), colors_middle = load_steps(sky.cloud_middle), colors_low = load_steps(sky.cloud_low);
  const int16x8_t ramp = field_lanes();
  const uint8x8_t faded = vdup_n_u8(uint8_t(fade));
  uint16_t *pixels[Rows];
  const uint16_t *depth[Rows];
  uint8x8_t rounds[Rows];
  for(int i = 0; i < Rows; ++i) {
    pixels[i] = band.pixels + size_t(row + i) * band.pixel_stride;
    depth[i] = band.depth + size_t(row + i) * band.depth_stride;
    rounds[i] = vshl_n_u8(vmovn_u16(vld1q_u16(bayer[(band.first_row + row + i) & 7])), 2);
  }
  int known = -1;
  int32_t right = 0;
  for(int x = 0; x < end; x += lanes) {
    uint16x8_t open[Rows];
    open[0] = vceqq_u16(vld1q_u16(depth[0] + x), vdupq_n_u16(0));
    uint16x8_t any = open[0];
    if constexpr(Rows == 2) {
      open[1] = vceqq_u16(vld1q_u16(depth[1] + x), vdupq_n_u16(0));
      any = vorrq_u16(any, open[1]);
    }
    if(none(any)) continue;
    const int group = x >> 3;
    const int32_t left = known == group ? right : field.at(shape, tile, group);
    right = field.at(shape, tile, group + 1);
    known = group + 1;
    if(std::max(left, right) <= sky.cloud_steps.offset) continue;
    const uint8x8_t thick = scale.level(between(left, right, ramp));
    uint8x8_t solid = thick;
    if constexpr(Sharp)
      solid = vmin_u8(vqshrn_n_u16(vmull_u8(vqsub_u8(thick, vdup_n_u8(sky.edge_start)), vdup_n_u8(sky.edge_gain)), 4), vdup_n_u8(240));
    const uint8x8_t thin = vsub_u8(vdup_n_u8(240), solid), dense = vsub_u8(vdup_n_u8(225), vshrn_n_u16(vmull_u8(thin, thin), 8));
    const uint8x8_t covered = vshrn_n_u16(vmull_u8(vsra_n_u8(dense, dense, 4), faded), 8);
    for(int i = 0; i < Rows; ++i) {
      const PixelBytes old = split(vld1q_u16(pixels[i] + x));
      const uint8x8_t step = FieldStepsNeon::step(thick, vshr_n_u8(rounds[i], 4)), cover = vand_u8(covered, vmovn_u16(open[i]));
      // 256 times the old channel plus the rounding, then a share of it swapped for the cloud's.
      const auto blend = [&](uint8x8_t from, uint8x8_t to) {
        return vshrn_n_u16(vmlsl_u8(vmlal_u8(interleave(rounds[i], from), to, cover), from, cover), 8);
      };
      vst1q_u16(pixels[i] + x, join(blend(old.high, vtbl2_u8(colors_high, step)), blend(old.middle, vtbl2_u8(colors_middle, step)),
                                    blend(old.low, vtbl2_u8(colors_low, step))));
    }
  }
}
#endif

// Where a screen row crosses the clouds. An even row and the one below it share one place, which nearly halves
// the cost; each still has its own dither. Returns how clear they are there, 0 to 255; 0 has nothing to draw.
inline uint32_t set_cloud_row(const PreparedSky &sky, int row, FieldRow &field) noexcept {
  const View &view = sky.view;
  // Bends the cloud layer down toward the horizon, so it does not shrink into noise there.
  constexpr float bend = 0.17f, lowest = 0.03f, clear_above = 0.24f;
  const float height = sky.own_rows ? float(row) : float(row & ~1) + 0.5f;
  const Vec3D ray = view.ray(-0.5f, height), middle = view.ray(view.center_x - 0.5f, height);
  const float distance = length(middle);
  const uint32_t fade = uint32_t(smooth(lowest, clear_above, middle.y / distance) * 255.0f);
  if(!fade) return 0;
  const float scale = 1.0f / ((middle.y + bend * distance) * sky.cloud_heights), across = scale / view.focal_x;
  field.u = turns(ray.x * scale) + sky.cloud_phase;
  field.v = turns(ray.z * scale);
  field.step_u = turns(view.right.x * across * 8);
  field.step_v = turns(view.right.z * across * 8);
  field.fine_v = sky.cloud_phase;
  field.fine_weight = sky.cloud_detail;
  return fade;
}

template<bool Sharp>
inline void draw_cloud_rows(const Band &band, const PreparedSky &sky, const NoiseTile &tile) noexcept {
  FieldRow field;
  int shared = 1;
  for(int y = 0; y < band.rows; y += shared) {
    const int row = band.first_row + y;
    shared = !sky.own_rows && !(row & 1) && y + 1 < band.rows ? 2 : 1;
    const uint32_t fade = set_cloud_row(sky, row, field);
    if(!fade) continue;
    int x = 0;
#if BLIT3D_EFFECTS_NEON
    x = band.width & ~7;
    if(shared == 2) cloud_groups<2, Sharp>(band, y, x, tile, field, sky, fade);
    else cloud_groups<1, Sharp>(band, y, x, tile, field, sky, fade);
#endif
    for(int i = y; i < y + shared; ++i)
      cloud_pixels<Sharp>(band.pixels + size_t(i) * band.pixel_stride, band.depth + size_t(i) * band.depth_stride, x, band.width,
                   bayer[(band.first_row + i) & 7], tile, field, sky, fade);
  }
}

inline void draw_clouds(const Band &band, const PreparedSky &sky, const NoiseTile &tile) noexcept {
  if(sky.sharp) draw_cloud_rows<true>(band, sky, tile);
  else draw_cloud_rows<false>(band, sky, tile);
}

// Stars, sun, moon and clouds, after every mesh and only where depth is 0. Needs the band's depth.
inline void draw_sky(const Band &band, const PreparedSky &sky, const NoiseTile &tile) noexcept {
  for(int i = 0; i < sky.stars; ++i) {
    const Star &star = sky.star[i];
    const int y = star.y - band.first_row;
    if(y < 0 || y >= band.rows || star.x >= band.width || band.depth[size_t(y) * band.depth_stride + size_t(star.x)]) continue;
    uint16_t &pixel = band.pixels[size_t(y) * band.pixel_stride + size_t(star.x)];
    const auto add = [&](uint32_t old, uint32_t light, uint32_t top) { return std::min(old + (light * star.level >> 12), top); };
    pixel = uint16_t(add(pixel >> 11, sky.star_high, 31) << 11 | add(pixel >> 5 & 63, sky.star_middle, 63) << 5 | add(pixel & 31, sky.star_low, 31));
  }
  draw_glow(band, sky.halo);
  draw_glow(band, sky.moon_halo);
  // The discs set behind the horizon even where no mesh covers it.
  Band above = band;
  above.rows = std::min(band.rows, sky.horizon - band.first_row);
  if(above.rows > 0) {
    draw_glow(above, sky.sun);
    draw_glow(above, sky.moon);
  }
  if(sky.clouds) draw_clouds(band, sky, tile);
}

}
