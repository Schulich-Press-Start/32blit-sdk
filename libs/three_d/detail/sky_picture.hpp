#pragma once

#include "effect_view.hpp"

// One copy of what runs once for a tile; a call costs next to nothing there.
#if defined(__GNUC__)
#define BLIT3D_SKY_CALL __attribute__((noinline)) inline
#else
#define BLIT3D_SKY_CALL inline
#endif

namespace sdk::effects {

// A painted panorama around the camera, infinitely far away. Columns go once around the horizon and rows
// from straight up to straight down. Directions are exact at the corners of small tiles and the place in
// the picture steps evenly between them, so a pixel costs two additions and a lookup.

// Sides of a panorama. A picture of only the upper half is four times as wide as high.
inline constexpr int smallest_sky_width = 16, largest_sky_width = 2048;
inline bool sky_picture_size(int width, int height) noexcept {
  return width >= smallest_sky_width && width <= largest_sky_width && !(width & (width - 1)) && (height * 2 == width || height * 4 == width);
}
// A picture of the upper half gets this many more rows, which fade into one colour below the horizon; 22 degrees.
inline int sky_picture_rows(int width, int height) noexcept { return height * 2 == width ? height : height + width / 16; }

struct SkyPicture {
  // Renderer pixels, red in the high bits.
  const uint16_t *pixels = nullptr;
  // The width is 1 << shift and a whole panorama half as high; the last of `rows` goes on below them.
  int shift = 0, rows = 0;
  bool smooth = false;
  uint32_t turn = 0;
  // The direction through the middle of pixel (0, 0), and its steps to the next column and row.
  Vec3D corner{}, across{}, down{};
  // Where straight up and straight down are on the screen.
  struct Pole {
    bool seen = false;
    float x = 0, y = 0;
  } poles[2];

  void set(const View &seen_from, float turned, bool soft) noexcept {
    corner = seen_from.ray(0, 0);
    const float right = 1.0f / seen_from.focal_x, up = -1.0f / seen_from.focal_y;
    across = {seen_from.right.x * right, seen_from.right.y * right, seen_from.right.z * right};
    down = {seen_from.up.x * up, seen_from.up.y * up, seen_from.up.z * up};
    turn = turns(turned);
    smooth = soft;
    for(int i = 0; i < 2; ++i) poles[i].seen = seen_from.project_direction({0, i ? -1.0f : 1.0f, 0}, poles[i].x, poles[i].y);
  }
};

// The angle of (x, y) in turns, from -0.5 to 0.5, to about a hundredth of a texel.
inline float arc_turns(float y, float x) noexcept {
  const float across = std::fabs(x), up = std::fabs(y), large = std::max(across, up);
  if(!(large > 0)) return 0;
  const float t = std::min(across, up) / large, s = t * t;
  const float arc = t * (0.15915132f + s * (-0.05293867f + s * (0.03080340f + s * (-0.01853087f + s * (0.00838004f - s * 0.00186549f)))));
  const float quarter = up > across ? 0.25f - arc : arc, half = x < 0 ? 0.5f - quarter : quarter;
  return y < 0 ? -half : half;
}

// `u` is a 32-bit fraction of a turn and `v` a row in units of 2^-16.
struct SkyPlace {
  uint32_t u;
  int32_t v;
};
BLIT3D_SKY_CALL SkyPlace sky_place(const SkyPicture &picture, int x, int y) noexcept {
  const float i = float(x), k = float(y);
  const Vec3D to{picture.corner.x + picture.across.x * i + picture.down.x * k, picture.corner.y + picture.across.y * i + picture.down.y * k,
                 picture.corner.z + picture.across.z * i + picture.down.z * k};
  const float around = arc_turns(to.x, -to.z), up = arc_turns(to.y, std::sqrt(to.x * to.x + to.z * to.z));
  // Steps between two places round down, so they stay a little inside the picture.
  constexpr int32_t margin = 256;
  const float whole = float(1 << picture.shift) * 65536.0f;
  // Smooth pixels blend the texels around a place, half a texel back from it.
  const int32_t back = picture.smooth ? 32768 : 0, last = (picture.rows - int(picture.smooth)) * 65536 - margin;
  return {(uint32_t(int32_t(around * 16777216.0f)) << 8) + 0x80000000u + picture.turn - (picture.smooth ? uint32_t(0x80000000u >> picture.shift) : 0u),
          std::clamp<int32_t>(int32_t((0.25f - up) * whole) - back, margin, last)};
}

inline uint16_t sky_texel(const SkyPicture &picture, SkyPlace at, uint32_t dither) noexcept {
  const uint32_t column = at.u >> (32 - picture.shift);
  const uint16_t *row = picture.pixels + (size_t(at.v >> 16) << picture.shift);
  if(!picture.smooth) return row[column];
  const uint16_t *below = row + (size_t(1) << picture.shift);
  const uint32_t next = (column + 1) & ((1u << picture.shift) - 1);
  const uint32_t right = at.u >> (27 - picture.shift) & 31, down = uint32_t(at.v) >> 11 & 31, left = 32 - right, up = 32 - down;
  const uint32_t a = row[column], b = row[next], c = below[column], d = below[next], round = dither * 16;
  const auto blend = [&](uint32_t shift, uint32_t mask) {
    return (((a >> shift & mask) * left + (b >> shift & mask) * right) * up + ((c >> shift & mask) * left + (d >> shift & mask) * right) * down + round) >> 10;
  };
  return uint16_t(blend(11, 31) << 11 | blend(5, 63) << 5 | blend(0, 31));
}

// The picture at one pixel, computed exactly.
inline uint16_t sky_picture_pixel(const SkyPicture &picture, int x, int y) noexcept {
  return sky_texel(picture, sky_place(picture, x, y), bayer[y & 7][x & 7]);
}

#if BLIT3D_EFFECTS_NEON
// Eight smooth pixels whose columns do not pass the picture's edge.
__attribute__((always_inline)) inline uint16x8_t smooth_sky_group(const SkyPicture &picture, SkyPlace at, SkyPlace step, uint16x8_t round) noexcept {
  static constexpr uint32_t ramp_values[4] = {0, 1, 2, 3};
  const uint32x4_t ramp = vld1q_u32(ramp_values);
  const uint32x4_t u = vmlaq_n_u32(vdupq_n_u32(at.u), ramp, step.u), v = vmlaq_n_u32(vdupq_n_u32(uint32_t(at.v)), ramp, uint32_t(step.v));
  const uint32x4_t u_far = vaddq_u32(u, vdupq_n_u32(step.u * 4)), v_far = vaddq_u32(v, vdupq_n_u32(uint32_t(step.v) * 4));
  const int32x4_t shift = vdupq_n_s32(picture.shift);
  const uint8x8_t right = vshr_n_u8(vshrn_n_u16(vcombine_u16(vshrn_n_u32(vshlq_u32(u, shift), 16), vshrn_n_u32(vshlq_u32(u_far, shift), 16)), 8), 3);
  const uint8x8_t down = vand_u8(vmovn_u16(vcombine_u16(vshrn_n_u32(v, 11), vshrn_n_u32(v_far, 11))), vdup_n_u8(31));
  const uint8x8_t left = vsub_u8(vdup_n_u8(32), right);
  const uint16x8_t below = vmovl_u8(down), above = vsubq_u16(vdupq_n_u16(32), below);
  uint16x8x2_t top{{vdupq_n_u16(0), vdupq_n_u16(0)}}, bottom = top;
  const size_t stride = size_t(1) << picture.shift;
  const auto next = [&] {
    const uint16_t *texel = picture.pixels + (size_t(at.v >> 16) << picture.shift) + (at.u >> (32 - picture.shift));
    at.u += step.u;
    at.v += step.v;
    return texel;
  };
#define BLIT3D_SKY_LANE(i) { const uint16_t *texel = next(); top = vld2q_lane_u16(texel, top, i); bottom = vld2q_lane_u16(texel + stride, bottom, i); }
  BLIT3D_SKY_LANE(0) BLIT3D_SKY_LANE(1) BLIT3D_SKY_LANE(2) BLIT3D_SKY_LANE(3)
  BLIT3D_SKY_LANE(4) BLIT3D_SKY_LANE(5) BLIT3D_SKY_LANE(6) BLIT3D_SKY_LANE(7)
#undef BLIT3D_SKY_LANE
  const PixelBytes a = split(top.val[0]), b = split(top.val[1]), c = split(bottom.val[0]), d = split(bottom.val[1]);
  const auto blend = [&](uint8x8_t p, uint8x8_t q, uint8x8_t r, uint8x8_t s) {
    const uint16x8_t upper = vmlal_u8(vmull_u8(p, left), q, right), lower = vmlal_u8(vmull_u8(r, left), s, right);
    return vshrq_n_u16(vmlaq_u16(vmlaq_u16(round, upper, above), lower, below), 10);
  };
  const uint16x8_t high = blend(a.high, b.high, c.high, d.high), middle = blend(a.middle, b.middle, c.middle, d.middle);
  return vsliq_n_u16(vsliq_n_u16(blend(a.low, b.low, c.low, d.low), middle, 5), high, 11);
}
#endif

// Columns [x, x + count) of one row: all of them when `Open`, else where no mesh covers it.
template<bool Open = false>
inline void sky_picture_run(uint16_t *pixels, const uint16_t *depth, int x, int count, const SkyPicture &picture, SkyPlace at, SkyPlace step,
                            const uint16_t *dither) noexcept {
  int i = 0;
#if BLIT3D_EFFECTS_NEON
  if(picture.smooth) {
    for(; i + lanes <= count; i += lanes, at.u += step.u * lanes, at.v += step.v * lanes) {
      uint16_t *out = pixels + x + i;
      const uint32_t end = at.u + step.u * (lanes - 1), edge = 0xffffffffu >> picture.shift;
      const uint32_t from = int32_t(step.u) < 0 ? end : at.u, to = int32_t(step.u) < 0 ? at.u : end;
      if(from > to || to >= ~edge) {
        SkyPlace place = at;
        for(int k = 0; k < lanes; ++k, place.u += step.u, place.v += step.v)
          if(Open || !depth[x + i + k]) out[k] = sky_texel(picture, place, dither[k]);
        continue;
      }
      const uint16x8_t smooth = smooth_sky_group(picture, at, step, vshlq_n_u16(vld1q_u16(dither), 4));
      vst1q_u16(out, Open ? smooth : vbslq_u16(vceqq_u16(vld1q_u16(depth + x + i), vdupq_n_u16(0)), smooth, vld1q_u16(out)));
    }
  }
#endif
  for(; i < count; ++i, at.u += step.u, at.v += step.v)
    if(Open || !depth[x + i]) pixels[x + i] = sky_texel(picture, at, dither[(x + i) & 7]);
}

// Turns places into byte offsets with constant shifts only: a column and a row each need one shift and one mask.
struct SkyAddress {
  const uint16_t *pixels;
  uint32_t columns, rows;
  int shift;
  explicit SkyAddress(const SkyPicture &picture) noexcept
    : pixels(picture.pixels), columns((2u << picture.shift) - 2u), rows(~((2u << picture.shift) - 1u)), shift(picture.shift) {}
  // A column in units of 2^-16; what passes the edge is masked away.
  uint32_t u(uint32_t turn) const noexcept { return uint32_t(int32_t(turn) >> (16 - shift)); }
  // A row times the width, in units of 2^-10.
  uint32_t v(int32_t row) const noexcept { return shift >= 6 ? uint32_t(row) << (shift - 6) : uint32_t(row >> (6 - shift)); }
  uint16_t texel(uint32_t at_u, uint32_t at_v) const noexcept {
    return *reinterpret_cast<const uint16_t *>(reinterpret_cast<const char *>(pixels) + ((at_u >> 15 & columns) | (at_v >> 9 & rows)));
  }
};

// A tile of 2^Across by 2^Down pixels between the places at its corners: two above, left and right, and two below.
template<int Across, int Down>
BLIT3D_SKY_CALL void sky_picture_tile(const Band &band, const SkyPicture &picture, int x, int y, const SkyPlace *above, const SkyPlace *below, bool open) noexcept {
  const auto part = [](uint32_t from, uint32_t to, int shift) { return uint32_t(int32_t(to - from) >> shift); };
  const SkyPlace left_step{part(above[0].u, below[0].u, Down), (below[0].v - above[0].v) >> Down};
  const SkyPlace right_step{part(above[1].u, below[1].u, Down), (below[1].v - above[1].v) >> Down};
  const int count = std::min(1 << Across, band.width - x), first = std::max(y, band.first_row), end = std::min(y + (1 << Down), band.first_row + band.rows);
  SkyPlace left{above[0].u + left_step.u * uint32_t(first - y), above[0].v + left_step.v * (first - y)};
  SkyPlace right{above[1].u + right_step.u * uint32_t(first - y), above[1].v + right_step.v * (first - y)};
  uint16_t *pixels = band.pixels + size_t(first - band.first_row) * band.pixel_stride + x;
  if(open && !picture.smooth && count == 1 << Across) {
    // The step across changes evenly from row to row, so a new row takes four additions.
    const SkyAddress address(picture);
    uint32_t row_u = address.u(left.u), row_v = address.v(left.v);
    uint32_t step_u = address.u(part(left.u, right.u, Across)), step_v = address.v((right.v - left.v) >> Across);
    const uint32_t down_u = address.u(left_step.u), down_v = address.v(left_step.v);
    const uint32_t bend_u = address.u(part(left_step.u, right_step.u, Across)), bend_v = address.v((right_step.v - left_step.v) >> Across);
    for(int rows = end - first; rows > 0; --rows, pixels += band.pixel_stride) {
      uint32_t u = row_u, v = row_v;
      // Unrolled completely, GCC works out every place before the first pixel and runs out of registers.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC unroll 4
#endif
      for(int i = 0; i < 1 << Across; ++i, u += step_u, v += step_v) pixels[i] = address.texel(u, v);
      row_u += down_u;
      row_v += down_v;
      step_u += bend_u;
      step_v += bend_v;
    }
    return;
  }
  const uint16_t *depth = band.depth + size_t(first - band.first_row) * band.depth_stride;
  for(int row = first; row < end; ++row, pixels += band.pixel_stride, depth += band.depth_stride) {
    const SkyPlace step{part(left.u, right.u, Across), (right.v - left.v) >> Across};
    if(open) sky_picture_run<true>(pixels - x, depth, x, count, picture, left, step, bayer[row & 7]);
    else sky_picture_run<false>(pixels - x, depth, x, count, picture, left, step, bayer[row & 7]);
    left.u += left_step.u;
    left.v += left_step.v;
    right.u += right_step.u;
    right.v += right_step.v;
  }
}

// How much of a tile the meshes leave open.
enum class SkyTile : uint8_t { Hidden, Mixed, Open };
inline SkyTile sky_tile(const Band &band, int x, int y, int across, int down) noexcept {
  const int count = std::min(across, band.width - x), first = std::max(y, band.first_row), end = std::min(y + down, band.first_row + band.rows);
  const uint16_t *depth = band.depth + size_t(first - band.first_row) * band.depth_stride + x;
#if BLIT3D_EFFECTS_NEON
  // Most tiles are all sky.
  if(count == 2 * lanes) {
    uint16x8_t any = vdupq_n_u16(0);
    const uint16_t *line = depth;
    for(int row = first; row < end; ++row, line += band.depth_stride) any = vorrq_u16(any, vorrq_u16(vld1q_u16(line), vld1q_u16(line + lanes)));
    const uint16x4_t either = vorr_u16(vget_low_u16(any), vget_high_u16(any));
    if(!vget_lane_u64(vreinterpret_u64_u16(either), 0)) return SkyTile::Open;
  }
#endif
  bool open = false, covered = false;
  for(int row = first; row < end; ++row, depth += band.depth_stride) {
    for(int i = 0; i < count; ++i) (depth[i] ? covered : open) = true;
    if(open && covered) return SkyTile::Mixed;
  }
  return open ? SkyTile::Open : SkyTile::Hidden;
}

// Fills every pixel of depth 0, after the meshes and before water, which shows it through.
inline void draw_sky_picture(const Band &band, const SkyPicture &picture) noexcept {
  constexpr int across = 16, down = 8, half = 8, fine = 4;
  // Places bend around a pole, so tiles nearer than this many pixels are half as wide, then a quarter, and next
  // to it every pixel is exact. That keeps them within about half a pixel.
  constexpr float bent = 64, curled = 20, whirl = 4;
  const auto near_pole = [&picture](int x, int y, int width, int height, float reach) {
    for(const auto &pole : picture.poles) {
      if(!pole.seen) continue;
      const float dx = pole.x - std::clamp(pole.x, float(x), float(x + width)), dy = pole.y - std::clamp(pole.y, float(y), float(y + height));
      if(dx * dx + dy * dy < reach * reach) return true;
    }
    return false;
  };
  const int end = band.first_row + band.rows;
  // Neighbours share their corners, above and below as well as left and right. Wider bands go in several parts.
  constexpr int tiles = 48;
  for(int begin = 0; begin < band.width; begin += tiles * across) {
    SkyPlace places[2][tiles + 1];
    uint64_t known[2] = {0, 0};
    int upper = 0;
    for(int y = band.first_row & ~(down - 1); y < end; y += down, upper ^= 1) {
      const int lower = upper ^ 1;
      known[lower] = 0;
      const auto place = [&](int line, int column) {
        if(known[line] >> column & 1) return;
        known[line] |= uint64_t(1) << column;
        places[line][column] = sky_place(picture, begin + column * across, line == upper ? y : y + down);
      };
      for(int tile = 0; tile < tiles && begin + tile * across < band.width; ++tile) {
        const int x = begin + tile * across;
        const SkyTile state = sky_tile(band, x, y, across, down);
        if(state == SkyTile::Hidden) continue;
        const bool open = state == SkyTile::Open;
        if(!near_pole(x, y, across, down, bent)) {
          place(upper, tile);
          place(upper, tile + 1);
          place(lower, tile);
          place(lower, tile + 1);
          sky_picture_tile<4, 3>(band, picture, x, y, places[upper] + tile, places[lower] + tile, open);
          continue;
        }
        SkyPlace middle[2][across / half + 1];
        for(int i = 0; i < 2; ++i)
          for(int k = 0; k <= across / half; ++k) middle[i][k] = sky_place(picture, x + k * half, y + i * down);
        for(int k = 0; k < across / half && x + k * half < band.width; ++k) {
          const int side = x + k * half;
          if(!near_pole(side, y, half, down, curled)) {
            sky_picture_tile<3, 3>(band, picture, side, y, middle[0] + k, middle[1] + k, open);
            continue;
          }
          for(int top = y; top < y + down; top += fine) {
            if(top >= end || top + fine <= band.first_row) continue;
            for(int left = side; left < std::min(side + half, band.width); left += fine) {
              if(!near_pole(left, top, fine, fine, whirl)) {
                const SkyPlace high[2] = {sky_place(picture, left, top), sky_place(picture, left + fine, top)};
                const SkyPlace low[2] = {sky_place(picture, left, top + fine), sky_place(picture, left + fine, top + fine)};
                sky_picture_tile<2, 2>(band, picture, left, top, high, low, open);
                continue;
              }
              for(int row = std::max(top, band.first_row); row < std::min(top + fine, end); ++row)
                for(int column = left; column < std::min(left + fine, band.width); ++column) {
                  const size_t line = size_t(row - band.first_row);
                  if(!band.depth[line * band.depth_stride + size_t(column)])
                    band.pixels[line * band.pixel_stride + size_t(column)] = sky_picture_pixel(picture, column, row);
                }
            }
          }
        }
      }
    }
  }
}

// The average colour of rows [from, to), at least one; pixels hold red in the high bits.
inline Color3D average_sky_rows(const uint16_t *pixels, int width, int from, int to) noexcept {
  to = std::max(to, from + 1);
  uint64_t red = 0, green = 0, blue = 0;
  for(const uint16_t *at = pixels + size_t(from) * size_t(width), *end = pixels + size_t(to) * size_t(width); at < end; ++at) {
    red += *at >> 11;
    green += *at >> 5 & 63;
    blue += *at & 31;
  }
  const uint64_t count = uint64_t(to - from) * uint64_t(width);
  const auto level = [count](uint64_t sum, uint64_t top) { return uint8_t((sum * 255 + count * top / 2) / (count * top)); };
  return {level(red, 31), level(green, 63), level(blue, 31)};
}

// Writes the rows below a picture of the upper half: its last row, fading into that row's average.
inline void continue_sky_picture(uint16_t *pixels, int width, int height, int rows) noexcept {
  const uint16_t *last = pixels + size_t(height - 1) * size_t(width);
  const Channels average = channels(average_sky_rows(pixels, width, height - 1, height), RedBits::High);
  for(int y = height; y < rows; ++y) {
    const float fade = smooth(0, float(rows - height), float(y - height + 1));
    for(int x = 0; x < width; ++x) {
      const uint32_t pixel = last[x];
      const Channels color = mix({float(pixel >> 11) * (255.0f / 31.0f), float(pixel >> 5 & 63) * (255.0f / 63.0f), float(pixel & 31) * (255.0f / 31.0f)}, average, fade);
      const uint32_t round = bayer[y & 7][x & 7];
      const auto level = [round](float value, float top) { return std::min(uint32_t(value * (top * 64.0f / 255.0f) + 0.01f) + round, uint32_t(top) * 64u + 63u); };
      pixels[size_t(y) * size_t(width) + size_t(x)] = pack64(level(color.high, 31), level(color.middle, 63), level(color.low, 31));
    }
  }
}

// The gradient that comes closest to a picture, for whatever takes its colour from the sky.
inline void set_picture_colors(const uint16_t *pixels, int width, int rows, Sky3DValue &sky) noexcept {
  // The row at an elevation in degrees.
  const auto row = [&](float degrees) { return std::clamp(int((90.0f - degrees) * float(width) / 360.0f), 0, rows - 1); };
  sky.top = average_sky_rows(pixels, width, 0, row(70));
  sky.middle = average_sky_rows(pixels, width, row(20), row(11));
  sky.horizon = average_sky_rows(pixels, width, row(4), row(0));
  sky.ground = average_sky_rows(pixels, width, row(-12), row(-50));
}

}

#undef BLIT3D_SKY_CALL
