#pragma once

#include "../vec3d_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#define BLIT3D_SPOT_NEON 1
#include <arm_neon.h>
#else
#define BLIT3D_SPOT_NEON 0
#endif

// Spot lights as a pass over finished pixels. A pixel's stored depth gives its place in the world, so the
// pool of light is round on a wall of two triangles, and no rasterizer path has to know about it. The owner
// thread prepares each light once per frame; the drawing functions only read it. Every row is computed from
// its distance to the screen's centre, so bands, lanes and a guard band cannot change a pixel, and the scalar
// code repeats the NEON code's operations so both give the same picture.
namespace sdk::spot_detail {

// Renderer3D depth is this times near_plane / view depth; 0 is background.
inline constexpr float depth_numerator = 32766.0f;
// Pixels handled at a time; spans start and end on a multiple of it.
inline constexpr int lanes = 8;
// A light's brightness factor in fixed point. Factors stop at 32767 / gain_one, about 16.
inline constexpr float gain_one = 2048.0f;

// How much an intensity of 1 multiplies the finished pixels. They already hold the surface's colour times the light
// of the scene, so the pool is divided by a typical share of that light: it is about as bright at noon as at night.
inline float gain_for(float ambient, float directional) noexcept {
  constexpr float ambient_share = 0.3f, directional_share = 0.7f, darkest = 0.1f;
  return 1.0f / std::max(ambient * ambient_share + std::min(directional, 1.0f) * directional_share, darkest);
}

inline float unit(float value) noexcept { return std::min(std::max(value, 0.0f), 1.0f); }

// The cone as squared cosines, so no angle is needed per pixel.
struct Cone {
  float outer = 0, scale = 1;
};
inline Cone cone(float angle, float softness) noexcept {
  constexpr float half_degree = 3.14159265f / 360.0f;
  const float outer = std::cos(angle * half_degree);
  // A little softness always remains: it hides the stairs of a perfectly hard edge.
  const float inner = std::cos(angle * half_degree * (1.0f - std::max(softness, 0.03f)));
  return {outer * outer, 1.0f / (inner * inner - outer * outer)};
}
// Brightness from 0 to 1 for a squared distance and a squared cosine, both relative to the light's range and
// axis. The light fades to nothing at its range and from the inner to the outer cone.
inline float brightness(float distance2, float cosine2, const Cone &cone) noexcept {
  const float edge = unit((cosine2 - cone.outer) * cone.scale), fade = std::max(1.0f - distance2, 0.0f);
  return edge * edge * (3.0f - 2.0f * edge) * fade * fade;
}
// The same for one point in the world; billboards drawn after the pass use it.
inline float brightness_at(const SpotLight3DValue &light, Vec3D point) noexcept {
  Vec3D axis = light.direction;
  if(!vec3d_normalize(axis)) return 0;
  const Vec3D to = vec3d_subtract(point, light.position);
  const float along = float(vec3d_dot(to, axis)), distance2 = float(vec3d_dot(to, to));
  if(along <= 0 || distance2 <= 0) return 0;
  return brightness(distance2 / (light.range * light.range), along * along / distance2, cone(light.angle, light.softness));
}

// The camera as the renderer's own view-projection matrix describes it.
struct View {
  Vec3D right{}, up{}, forward{};
  float offset_x = 0, offset_y = 0, offset_z = 0;
  // Slope per pixel, and pixels per unit of slope.
  float step_x = 0, step_y = 0, focal_x = 0, focal_y = 0;
  float near_plane = 0;

  View(const float *matrix, float near, int width, int height) noexcept : near_plane(near) {
    right = {matrix[0], matrix[4], matrix[8]};
    up = {matrix[1], matrix[5], matrix[9]};
    forward = {matrix[3], matrix[7], matrix[11]};
    const float scale_x = std::sqrt(right.x * right.x + right.y * right.y + right.z * right.z);
    const float scale_y = std::sqrt(up.x * up.x + up.y * up.y + up.z * up.z);
    right = {right.x / scale_x, right.y / scale_x, right.z / scale_x};
    up = {up.x / scale_y, up.y / scale_y, up.z / scale_y};
    offset_x = matrix[12] / scale_x;
    offset_y = matrix[13] / scale_y;
    offset_z = matrix[15];
    focal_x = scale_x * float(width) * 0.5f;
    focal_y = scale_y * float(height) * 0.5f;
    step_x = 1.0f / focal_x;
    step_y = 1.0f / focal_y;
  }
  Vec3D turn(Vec3D v) const noexcept {
    return {right.x * v.x + right.y * v.y + right.z * v.z, up.x * v.x + up.y * v.y + up.z * v.z,
            forward.x * v.x + forward.y * v.y + forward.z * v.z};
  }
  // A world position as distances to the right, up and ahead of the eye.
  Vec3D place(Vec3D v) const noexcept {
    const Vec3D turned = turn(v);
    return {turned.x + offset_x, turned.y + offset_y, turned.z + offset_z};
  }
};

// One light in one view. With s = 1 / stored depth and u, v the distance from the screen's centre in pixels:
//   squared distance = s * (s * (square + u*u*square_x + v*v*square_y) - (cross + u*cross_x + v*cross_y)) + fixed
//   distance along the axis = s * (along + u*along_x + v*along_y) - along_fixed
// Distances are in units of the light's range.
struct Light {
  float square, cross, fixed;
  // Loaded as a pair.
  float square_x, cross_x;
  float square_y, cross_y;
  float along, along_x, along_y, along_fixed;
  // Turns a squared cosine into 0 at the outer cone and 1 at the inner one.
  float edge_scale, edge_offset;
  // Stored depths outside this range are out of reach.
  uint16_t depth_low, depth_high;
  // Brightness factor per channel, named after where the channel sits in the pixel.
  int16_t high, middle, low;
  int16_t first_row, last_row;
};

template<int Width, int Height>
struct Lights {
  static_assert(Width % lanes == 0);
  // The pixels [left, right) a light can reach in each row, in units of `lanes`; empty when equal.
  struct Span {
    uint8_t left, right;
  };
  static_assert(Width / lanes <= 255);
  Light lights[max_spot_lights3d];
  Span spans[max_spot_lights3d][Height];
  uint8_t count = 0;
};

// The corners of a shape that holds the whole lit volume, in the space of View::place(): the lamp, and two
// rings of eight that enclose the far end of the cone. The rings are at the cone's rim and where the
// tangents of its rounded end meet.
inline constexpr int ring = 8, corner_count = 2 * ring + 1;
inline void corners(Vec3D lamp, Vec3D axis, float range, float half_angle, Vec3D *result) noexcept {
  Vec3D side = vec3d_cross(axis, std::fabs(axis.y) < 0.9f ? Vec3D{0, 1, 0} : Vec3D{1, 0, 0});
  vec3d_normalize(side);
  const Vec3D other = vec3d_cross(axis, side);
  // A ring of eight points has to stand out this far for its edges to clear the circle.
  constexpr float clearance = 1.0824f, half_root = 0.70710678f;
  constexpr float turn[ring][2] = {{1, 0}, {half_root, half_root}, {0, 1}, {-half_root, half_root},
                                   {-1, 0}, {-half_root, -half_root}, {0, -1}, {half_root, -half_root}};
  const float ahead[2] = {range * std::cos(half_angle), range};
  const float wide[2] = {range * std::sin(half_angle) * clearance, range * std::tan(half_angle * 0.5f) * clearance};
  *result++ = lamp;
  for(int i = 0; i < 2; ++i)
    for(const auto &t : turn) {
      const float a = ahead[i], b = wide[i] * t[0], c = wide[i] * t[1];
      *result++ = {lamp.x + axis.x * a + side.x * b + other.x * c, lamp.y + axis.y * a + side.y * b + other.y * c,
                   lamp.z + axis.z * a + side.z * b + other.z * c};
    }
}

// Fills the spans of the smallest convex outline around `points` and reports the rows it touches.
struct Point {
  float x, y;
};
template<int Width, class Span>
bool outline_spans(Point *points, int count, int height, Span *spans, Light &light) noexcept {
  std::sort(points, points + count, [](const Point &a, const Point &b) { return a.y < b.y || (a.y == b.y && a.x < b.x); });
  const auto row_limit = [&](float y) { return int(std::ceil(std::min(std::max(y, -1.0f), float(height) + 1.0f) - 0.5f)); };
  const int first = std::max(row_limit(points[0].y), 0), last = std::min(row_limit(points[count - 1].y), height) - 1;
  if(first > last) return false;
  for(const int side : {-1, 1}) {
    // The chain of outline points on this side, from top to bottom.
    int chain[96], size = 0;
    for(int i = 0; i < count; ++i) {
      while(size >= 2) {
        const Point &a = points[chain[size - 2]], &b = points[chain[size - 1]];
        if(((b.x - a.x) * (points[i].y - a.y) - (points[i].x - a.x) * (b.y - a.y)) * float(side) > 0) break;
        --size;
      }
      chain[size++] = i;
    }
    for(int i = 0; i + 1 < size; ++i) {
      const Point &a = points[chain[i]], &b = points[chain[i + 1]];
      const int begin = std::max(row_limit(a.y), first), end = std::min(row_limit(b.y), last + 1);
      if(begin >= end) continue;
      const float slope = (b.x - a.x) / (b.y - a.y);
      for(int y = begin; y < end; ++y) {
        const float x = std::min(std::max(a.x + (float(y) + 0.5f - a.y) * slope, -2.0f), float(Width) + 2.0f);
        // One pixel of slack covers rounding.
        if(side < 0) spans[y].left = uint8_t(std::max(int(x) - 1, 0) / lanes);
        else spans[y].right = uint8_t((std::min(std::max(int(x) + 2, 0), Width) + lanes - 1) / lanes);
      }
    }
  }
  light.first_row = int16_t(first);
  light.last_row = int16_t(last);
  return true;
}

// Adds one light to the frame; false when it cannot reach the picture. `gain` is how much an intensity of 1
// multiplies the finished pixels where the light is brightest.
template<int Width, int Height>
bool prepare(const SpotLight3DValue &value, const View &view, float gain, Lights<Width, Height> &result) noexcept {
  constexpr float half_degree = 3.14159265f / 360.0f;
  Vec3D direction = value.direction;
  if(!(value.intensity > 0) || !vec3d_normalize(direction)) return false;
  const Vec3D lamp = view.place(value.position), axis = view.turn(direction);

  Vec3D shape[corner_count];
  corners(lamp, axis, value.range, value.angle * half_degree, shape);
  // Every line between a point in front of the near plane and one behind it is cut at the plane. That adds
  // more points than needed, and never too few.
  Point points[corner_count + (corner_count / 2) * (corner_count / 2 + 1)];
  int count = 0;
  float nearest = view.near_plane, farthest = 0, closest = shape[0].z;
  const auto add = [&](float x, float y, float z) {
    points[count++] = {float(Width) * 0.5f + x / z * view.focal_x, float(Height) * 0.5f - y / z * view.focal_y};
  };
  for(const auto &p : shape) {
    closest = std::min(closest, p.z);
    farthest = std::max(farthest, p.z);
    if(p.z >= nearest) add(p.x, p.y, p.z);
    else for(const auto &q : shape) {
      if(q.z < nearest) continue;
      const float t = (nearest - p.z) / (q.z - p.z);
      add(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, nearest);
    }
  }
  if(!count) return false;
  nearest = std::max(nearest, closest);

  Light &light = result.lights[result.count];
  auto *spans = result.spans[result.count];
  for(int y = 0; y < Height; ++y) spans[y] = {0, 0};
  if(!outline_spans<Width>(points, count, Height, spans, light)) return false;

  const float depth_scale = depth_numerator * view.near_plane, inverse = 1.0f / value.range, inverse2 = inverse * inverse;
  light.depth_low = uint16_t(std::max(depth_scale / farthest - 1.0f, 1.0f));
  light.depth_high = uint16_t(std::min(depth_scale / nearest + 2.0f, 32767.0f));
  light.square = depth_scale * depth_scale * inverse2;
  light.square_x = light.square * view.step_x * view.step_x;
  light.square_y = light.square * view.step_y * view.step_y;
  light.cross = 2.0f * depth_scale * inverse2 * lamp.z;
  light.cross_x = 2.0f * depth_scale * inverse2 * lamp.x * view.step_x;
  light.cross_y = 2.0f * depth_scale * inverse2 * lamp.y * view.step_y;
  light.fixed = (lamp.x * lamp.x + lamp.y * lamp.y + lamp.z * lamp.z) * inverse2;
  light.along = depth_scale * inverse * axis.z;
  light.along_x = depth_scale * inverse * axis.x * view.step_x;
  light.along_y = depth_scale * inverse * axis.y * view.step_y;
  light.along_fixed = (lamp.x * axis.x + lamp.y * axis.y + lamp.z * axis.z) * inverse;
  const Cone edge = cone(value.angle, value.softness);
  light.edge_scale = edge.scale;
  light.edge_offset = edge.outer * edge.scale;
  const auto factor = [&](uint8_t channel) {
    return int16_t(std::min(float(channel) * (value.intensity * gain * gain_one / 255.0f), 32767.0f));
  };
  // The renderer's bands hold red in the high bits.
  light.high = factor(value.color.r);
  light.middle = factor(value.color.g);
  light.low = factor(value.color.b);
  ++result.count;
  return true;
}

// Ordered 8x8 rounding pattern in 64ths of a shade, by distance from the screen's centre.
inline constexpr uint16_t pattern[8][8] = {
  {0, 32, 8, 40, 2, 34, 10, 42},  {48, 16, 56, 24, 50, 18, 58, 26}, {12, 44, 4, 36, 14, 46, 6, 38},  {60, 28, 52, 20, 62, 30, 54, 22},
  {3, 35, 11, 43, 1, 33, 9, 41},  {51, 19, 59, 27, 49, 17, 57, 25}, {15, 47, 7, 39, 13, 45, 5, 37},  {63, 31, 55, 23, 61, 29, 53, 21}};

// The values of one light that stay the same along a row.
struct Row {
  float square, cross, along;
};
inline Row row_of(const Light &light, float v) noexcept {
  return {light.square + v * v * light.square_y, light.cross + v * light.cross_y, light.along + v * light.along_y};
}

// What VRECPE returns, from its definition in the Arm architecture manual, for a normal positive number.
struct ReciprocalDigits {
  uint32_t of[256] = {};
  constexpr ReciprocalDigits() {
    for(uint32_t i = 0; i < 256; ++i) {
      const uint32_t odd = 2 * (256 + i) + 1;
      of[i] = ((524288 + odd) / (2 * odd) - 256) << 15;
    }
  }
};
inline constexpr ReciprocalDigits reciprocal_digits;
inline float reciprocal_estimate(float value) noexcept {
  uint32_t bits;
  std::memcpy(&bits, &value, 4);
  bits = (253 - (bits >> 23)) << 23 | reciprocal_digits.of[bits >> 15 & 255];
  std::memcpy(&value, &bits, 4);
  return value;
}
inline float reciprocal(float value) noexcept {
  const float estimate = reciprocal_estimate(value), product = value * estimate, rest = 2.0f - product;
  return estimate * rest;
}
inline int16_t level1(uint16_t depth, float u, const Light &light, const Row &row) noexcept {
  const float s = reciprocal(float(depth));
  const float square = row.square + u * u * light.square_x, cross = row.cross + u * light.cross_x, along = row.along + u * light.along_x;
  const float distance2 = std::max((square * s - cross) * s + light.fixed, 1e-6f);
  const float ahead = std::max(along * s - light.along_fixed, 0.0f);
  const float cosine2 = ahead * ahead * reciprocal(distance2);
  const float edge = std::min(std::max(cosine2 * light.edge_scale - light.edge_offset, 0.0f), 1.0f);
  const float fade = std::max(1.0f - distance2, 0.0f);
  const float ramp = edge * edge * (3.0f - (edge + edge));
  return int16_t(ramp * (fade * fade) * 32767.0f);
}
// How bright the light is at each pixel of [begin, end), from 0 to 32767. Returns false when it reaches none.
// The _scalar functions are the reference for the NEON ones and must give the same values.
inline bool light_levels_scalar(const Light &light, const uint16_t *depth, int begin, int end, int center_x, float v, int16_t *levels) noexcept {
  const Row row = row_of(light, v);
  int16_t any = 0;
  for(int x = begin; x < end; ++x) {
    const float u = float(x - center_x) + 0.5f;
    levels[x] = depth[x] >= light.depth_low && depth[x] <= light.depth_high ? level1(depth[x], u, light, row) : int16_t(0);
    any |= levels[x];
  }
  return any != 0;
}

// One light's part in a row of pixels.
struct Share {
  const int16_t *levels;
  int begin, end;
  int16_t high, middle, low;
};

// (2 * a * b) >> 16, as the NEON instruction does it.
inline int32_t high_product(int32_t a, int32_t b) noexcept { return (a * b) >> 15; }

// A channel moves this much of a red or blue step toward grey before it is scaled up. That is as far as rounding can
// have moved it, and a dark surface would otherwise light up in the colours of that rounding.
inline constexpr int16_t calm = 512;

// Brightens [begin, end) by the sum of the lights. Each channel is scaled up from the middle of the shade it was
// rounded down to, so dark surfaces answer too, and the result is rounded with the pattern.
inline void brighten_scalar(uint16_t *pixels, int begin, int end, const Share *shares, int count, const uint16_t *round) noexcept {
  for(int x = begin; x < end; ++x) {
    int32_t high = 0, middle = 0, low = 0, any = 0;
    for(int i = 0; i < count; ++i) {
      const Share &share = shares[i];
      if(x < share.begin || x >= share.end) continue;
      const int32_t level = share.levels[x];
      any |= level;
      high = std::min(high + high_product(level, share.high), 32767);
      middle = std::min(middle + high_product(level, share.middle), 32767);
      low = std::min(low + high_product(level, share.low), 32767);
    }
    if(!any) continue;
    const int32_t h = pixels[x] >> 11, m = pixels[x] >> 5 & 63, l = pixels[x] & 31, r = round[x & 7];
    const int32_t own_h = h << 10 | 512, own_m = m << 9 | 256, own_l = l << 10 | 512;
    const int32_t grey = (((own_h + own_l) >> 1) + own_m) >> 1;
    const auto base = [&](int32_t own) { return own - std::min(std::max(own - grey, -int32_t(calm)), int32_t(calm)); };
    high = std::min(high_product(high, base(own_h)) + (h << 6) + r, 2047);
    middle = std::min(high_product(middle, base(own_m)) + (m << 5) + (r >> 1), 2047);
    low = std::min(high_product(low, base(own_l)) + (l << 6) + r, 2047);
    pixels[x] = uint16_t((high >> 6) << 11 | (middle >> 5) << 5 | low >> 6);
  }
}

#if BLIT3D_SPOT_NEON
inline float32x4_t reciprocal(float32x4_t value, float32x4_t two) noexcept {
  const float32x4_t estimate = vrecpeq_f32(value);
  return vmulq_f32(estimate, vsubq_f32(two, vmulq_f32(value, estimate)));
}
// The values of one light and row, held in registers as far as they fit.
struct RowValues {
  float32x4_t square, cross, fixed, along, along_fixed, edge_offset;
  // square_x with cross_x, and along_x with edge_scale.
  float32x2_t steps, along_and_edge;
  RowValues(const Light &light, const Row &row) noexcept
    : square(vdupq_n_f32(row.square)), cross(vdupq_n_f32(row.cross)), fixed(vdupq_n_f32(light.fixed)), along(vdupq_n_f32(row.along)),
      along_fixed(vdupq_n_f32(light.along_fixed)), edge_offset(vdupq_n_f32(light.edge_offset)), steps(vld1_f32(&light.square_x)) {
    const float pair[2] = {light.along_x, light.edge_scale};
    along_and_edge = vld1_f32(pair);
  }
};
inline int16x4_t level4(uint16x4_t depth, float32x4_t u, const RowValues &row) noexcept {
  const float32x4_t zero = vdupq_n_f32(0), one = vdupq_n_f32(1), two = vdupq_n_f32(2);
  const float32x4_t s = reciprocal(vcvtq_f32_u32(vmovl_u16(depth)), two);
  const float32x4_t square = vaddq_f32(row.square, vmulq_lane_f32(vmulq_f32(u, u), row.steps, 0));
  const float32x4_t cross = vaddq_f32(row.cross, vmulq_lane_f32(u, row.steps, 1));
  const float32x4_t along = vaddq_f32(row.along, vmulq_lane_f32(u, row.along_and_edge, 0));
  float32x4_t distance2 = vaddq_f32(vmulq_f32(vsubq_f32(vmulq_f32(square, s), cross), s), row.fixed);
  distance2 = vmaxq_f32(distance2, vdupq_n_f32(1e-6f));
  const float32x4_t ahead = vmaxq_f32(vsubq_f32(vmulq_f32(along, s), row.along_fixed), zero);
  const float32x4_t cosine2 = vmulq_f32(vmulq_f32(ahead, ahead), reciprocal(distance2, two));
  float32x4_t edge = vsubq_f32(vmulq_lane_f32(cosine2, row.along_and_edge, 1), row.edge_offset);
  edge = vminq_f32(vmaxq_f32(edge, zero), one);
  const float32x4_t fade = vmaxq_f32(vsubq_f32(one, distance2), zero);
  const float32x4_t ramp = vmulq_f32(vmulq_f32(edge, edge), vsubq_f32(vdupq_n_f32(3), vaddq_f32(edge, edge)));
  const float32x4_t level = vmulq_f32(ramp, vmulq_f32(fade, fade));
  return vqmovn_s32(vcvtq_s32_f32(vmulq_f32(level, vdupq_n_f32(32767.0f))));
}
inline bool light_levels_neon(const Light &light, const uint16_t *depth, int begin, int end, int center_x, float v, int16_t *levels) noexcept {
  const RowValues row(light, row_of(light, v));
  static constexpr float ramp[4] = {0, 1, 2, 3};
  float32x4_t left = vaddq_f32(vld1q_f32(ramp), vdupq_n_f32(float(begin - center_x) + 0.5f));
  const uint16x8_t lowest = vdupq_n_u16(light.depth_low), reach = vdupq_n_u16(uint16_t(light.depth_high - light.depth_low));
  int16x8_t any = vdupq_n_s16(0);
  for(int x = begin; x < end; x += lanes) {
    const uint16x8_t stored = vld1q_u16(depth + x);
    const uint16x8_t reached = vcleq_u16(vsubq_u16(stored, lowest), reach);
    int16x8_t level = vdupq_n_s16(0);
    if(vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(reached)), 0)) {
      const float32x4_t right = vaddq_f32(left, vdupq_n_f32(4));
      level = vcombine_s16(level4(vget_low_u16(stored), left, row), level4(vget_high_u16(stored), right, row));
      level = vandq_s16(level, vreinterpretq_s16_u16(reached));
      any = vorrq_s16(any, level);
    }
    vst1q_s16(levels + x, level);
    left = vaddq_f32(left, vdupq_n_f32(float(lanes)));
  }
  return vget_lane_s64(vreinterpret_s64_s16(vorr_s16(vget_low_s16(any), vget_high_s16(any))), 0) != 0;
}
inline int16x8_t calmed(int16x8_t own, int16x8_t grey) noexcept {
  return vsubq_s16(own, vminq_s16(vmaxq_s16(vsubq_s16(own, grey), vdupq_n_s16(-calm)), vdupq_n_s16(calm)));
}
inline void brighten_neon(uint16_t *pixels, int begin, int end, const Share *shares, int count, const uint16_t *round) noexcept {
  const uint16x8_t round6 = vld1q_u16(round), round5 = vshrq_n_u16(round6, 1);
  const int16x8_t top = vdupq_n_s16(2047);
  for(int x = begin; x < end; x += lanes) {
    int16x8_t high = vdupq_n_s16(0), middle = high, low = high, any = high;
    for(int i = 0; i < count; ++i) {
      const Share &share = shares[i];
      if(x < share.begin || x >= share.end) continue;
      const int16x8_t level = vld1q_s16(share.levels + x);
      any = vorrq_s16(any, level);
      high = vqaddq_s16(high, vqdmulhq_n_s16(level, share.high));
      middle = vqaddq_s16(middle, vqdmulhq_n_s16(level, share.middle));
      low = vqaddq_s16(low, vqdmulhq_n_s16(level, share.low));
    }
    if(!vget_lane_s64(vreinterpret_s64_s16(vorr_s16(vget_low_s16(any), vget_high_s16(any))), 0)) continue;
    const uint16x8_t pixel = vld1q_u16(pixels + x);
    const int16x8_t h = vreinterpretq_s16_u16(vshrq_n_u16(pixel, 11));
    const int16x8_t m = vreinterpretq_s16_u16(vandq_u16(vshrq_n_u16(pixel, 5), vdupq_n_u16(63)));
    const int16x8_t l = vreinterpretq_s16_u16(vandq_u16(pixel, vdupq_n_u16(31)));
    const int16x8_t own_h = vorrq_s16(vshlq_n_s16(h, 10), vdupq_n_s16(512));
    const int16x8_t own_m = vorrq_s16(vshlq_n_s16(m, 9), vdupq_n_s16(256));
    const int16x8_t own_l = vorrq_s16(vshlq_n_s16(l, 10), vdupq_n_s16(512));
    const int16x8_t grey = vhaddq_s16(vhaddq_s16(own_h, own_l), own_m);
    high = vqdmulhq_s16(high, calmed(own_h, grey));
    middle = vqdmulhq_s16(middle, calmed(own_m, grey));
    low = vqdmulhq_s16(low, calmed(own_l, grey));
    high = vminq_s16(vqaddq_s16(vqaddq_s16(high, vshlq_n_s16(h, 6)), vreinterpretq_s16_u16(round6)), top);
    middle = vminq_s16(vqaddq_s16(vqaddq_s16(middle, vshlq_n_s16(m, 5)), vreinterpretq_s16_u16(round5)), top);
    low = vminq_s16(vqaddq_s16(vqaddq_s16(low, vshlq_n_s16(l, 6)), vreinterpretq_s16_u16(round6)), top);
    // The five or six whole bits of each channel now end at bit 10.
    uint16x8_t lit = vshlq_n_u16(vreinterpretq_u16_s16(high), 5);
    lit = vsriq_n_u16(lit, vshlq_n_u16(vreinterpretq_u16_s16(middle), 5), 5);
    lit = vsriq_n_u16(lit, vshlq_n_u16(vreinterpretq_u16_s16(low), 5), 11);
    vst1q_u16(pixels + x, lit);
  }
}
#endif

// Lights the rows [first_row, first_row + rows); `pixels` and `depth` start at the first of them.
template<int Width, int Height>
void light_band(uint16_t *pixels, const uint16_t *depth, int first_row, int rows, const Lights<Width, Height> &lights) noexcept {
#if BLIT3D_SPOT_NEON
  const auto measure = light_levels_neon;
  const auto apply = brighten_neon;
#else
  const auto measure = light_levels_scalar;
  const auto apply = brighten_scalar;
#endif
  int16_t levels[max_spot_lights3d][Width];
  static_assert(Width / 2 % lanes == 0, "the rounding pattern is placed from the screen's centre");
  for(int y = first_row; y < first_row + rows; ++y, pixels += Width, depth += Width) {
    Share shares[max_spot_lights3d];
    int count = 0, begin = Width, end = 0;
    const float v = float(Height / 2 - y) - 0.5f;
    for(int i = 0; i < lights.count; ++i) {
      const auto span = lights.spans[i][y];
      if(span.left >= span.right) continue;
      const int from = span.left * lanes, to = span.right * lanes;
      const Light &light = lights.lights[i];
      if(!measure(light, depth, from, to, Width / 2, v, levels[count])) continue;
      shares[count] = {levels[count], from, to, light.high, light.middle, light.low};
      begin = std::min(begin, from);
      end = std::max(end, to);
      ++count;
    }
    if(count) apply(pixels, begin, end, shares, count, pattern[(y - Height / 2) & 7]);
  }
}

}
