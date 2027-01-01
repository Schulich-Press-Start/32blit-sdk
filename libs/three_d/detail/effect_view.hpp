#pragma once

#include "../environment_3d.hpp"
#include "../vec3d_math.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#define BLIT3D_EFFECTS_NEON 1
#include <arm_neon.h>
#else
#define BLIT3D_EFFECTS_NEON 0
#endif

// Shared by the atmosphere passes (sky, fog, weather, water and lens flare). Each pass prepares its
// values once per frame on the owner thread; the drawing functions then only read them, so any number
// of bands and lanes give the same picture. Per-pixel work is integer, so NEON equals scalar code.
namespace sdk::effects {

// Renderer3D depth is this times near_plane / view depth; 0 is background.
inline constexpr float depth_numerator = 32766.0f;

// Which end of an RGB565 pixel holds red: the high bits in the renderer's bands, the low bits in SDK surfaces.
enum class RedBits : uint8_t { High, Low };

// A colour from 0 to 255 per channel, named after where the channel sits in the pixel.
struct Channels {
  float high, middle, low;
};

inline Channels channels(Color3D color, RedBits red) noexcept {
  const float r = float(color.r), g = float(color.g), b = float(color.b);
  return red == RedBits::High ? Channels{r, g, b} : Channels{b, g, r};
}
inline Channels mix(const Channels &a, const Channels &b, float t) noexcept {
  return {a.high + (b.high - a.high) * t, a.middle + (b.middle - a.middle) * t, a.low + (b.low - a.low) * t};
}
inline float unit(float value) noexcept { return std::clamp(value, 0.0f, 1.0f); }
inline float smooth(float low, float high, float value) noexcept {
  const float t = unit((value - low) / (high - low));
  return t * t * (3.0f - 2.0f * t);
}

// Ordered 8x8 dither, 0 to 63, by absolute screen position.
inline constexpr uint16_t bayer[8][8] = {
  {0, 32, 8, 40, 2, 34, 10, 42},  {48, 16, 56, 24, 50, 18, 58, 26}, {12, 44, 4, 36, 14, 46, 6, 38},  {60, 28, 52, 20, 62, 30, 54, 22},
  {3, 35, 11, 43, 1, 33, 9, 41},  {51, 19, 59, 27, 49, 17, 57, 25}, {15, 47, 7, 39, 13, 45, 5, 37},  {63, 31, 55, 23, 61, 29, 53, 21}};

inline constexpr int lanes = 8;

// Channel sums in units of 1/64 become one pixel; each must stay below 32 * 64 or 64 * 64.
inline uint16_t pack64(uint32_t high, uint32_t middle, uint32_t low) noexcept {
  return uint16_t((high >> 6) << 11 | (middle >> 6) << 5 | low >> 6);
}
inline uint16_t plain_color(const Channels &c) noexcept {
  const auto level = [](float value, float top) { return uint32_t(value * (top / 255.0f) + 0.5f); };
  return uint16_t(level(c.high, 31) << 11 | level(c.middle, 63) << 5 | level(c.low, 31));
}

// (2 * a * b) >> 16, as the NEON instruction does it; only -32768 * -32768 would differ.
inline int32_t high_product(int32_t a, int32_t b) noexcept { return (a * b) >> 15; }

#if BLIT3D_EFFECTS_NEON
inline uint16x8_t pack64(uint16x8_t high, uint16x8_t middle, uint16x8_t low) noexcept {
  return vsriq_n_u16(vsriq_n_u16(vshlq_n_u16(high, 5), vshlq_n_u16(middle, 4), 5), vshlq_n_u16(low, 5), 11);
}
// A pixel's channels as bytes, and back; `high` and `low` stay below 32 and `middle` below 64. Half-width
// registers take half the cycles of full ones on a Cortex-A7.
struct PixelBytes {
  uint8x8_t high, middle, low;
};
inline PixelBytes split(uint16x8_t pixel) noexcept {
  return {vshr_n_u8(vshrn_n_u16(pixel, 8), 3), vand_u8(vshrn_n_u16(pixel, 5), vdup_n_u8(63)), vand_u8(vmovn_u16(pixel), vdup_n_u8(31))};
}
inline uint16x8_t interleave(uint8x8_t even, uint8x8_t odd) noexcept {
  const uint8x8x2_t both = vzip_u8(even, odd);
  return vreinterpretq_u16_u8(vcombine_u8(both.val[0], both.val[1]));
}
inline uint16x8_t join(uint8x8_t high, uint8x8_t middle, uint8x8_t low) noexcept {
  return interleave(vsli_n_u8(low, middle, 5), vsra_n_u8(vshl_n_u8(high, 3), middle, 3));
}
inline bool none(uint16x8_t mask) noexcept { return !vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(mask)), 0); }
#endif

// Rows [first_row, first_row + rows) of a frame. The pointers are at the first of them, so a whole
// frame is a band that starts at row 0. Strides count pixels.
struct Band {
  uint16_t *pixels = nullptr;
  size_t pixel_stride = 0;
  // Only water writes depth. The lens flare runs without it.
  uint16_t *depth = nullptr;
  size_t depth_stride = 0;
  int width = 0;
  int first_row = 0;
  int rows = 0;
};

// The camera of the rendered frame, guard band included.
struct View {
  Vec3D eye{}, right{1, 0, 0}, up{0, 1, 0}, forward{0, 0, -1};
  // Pixels per unit of slope, and the screen's centre.
  float focal_x = 1, focal_y = 1, center_x = 0, center_y = 0;
  float near_plane = 0.1f;
  int width = 0, height = 0;

  // False for a camera Renderer3D::set_camera would refuse.
  bool set(const Camera3DValue &camera, int frame_width, int frame_height) noexcept {
    if(frame_width <= 0 || frame_height <= 0 || !camera_basis3d(camera, forward, right, up)) return false;
    constexpr float half_degree = 3.14159265f / 360.0f;
    const float tangent = std::tan(camera.fov_degrees * half_degree);
    const float aspect = camera.aspect_ratio > 0 ? camera.aspect_ratio : float(frame_width) / float(frame_height);
    eye = camera.position;
    center_x = float(frame_width) * 0.5f;
    center_y = float(frame_height) * 0.5f;
    focal_y = center_y / tangent;
    focal_x = center_x / (tangent * aspect);
    near_plane = camera.near_plane;
    width = frame_width;
    height = frame_height;
    return true;
  }
  // The direction through the middle of a pixel, one unit long along `forward`.
  Vec3D ray(float x, float y) const noexcept {
    const float a = (x + 0.5f - center_x) / focal_x, b = (center_y - y - 0.5f) / focal_y;
    return {forward.x + right.x * a + up.x * b, forward.y + right.y * a + up.y * b, forward.z + right.z * a + up.z * b};
  }
  // A world direction's x, y and depth relative to the camera.
  Vec3D turn(Vec3D v) const noexcept {
    return {right.x * v.x + right.y * v.y + right.z * v.z, up.x * v.x + up.y * v.y + up.z * v.z,
            forward.x * v.x + forward.y * v.y + forward.z * v.z};
  }
  float column(float x, float inverse_depth) const noexcept { return center_x + x * inverse_depth * focal_x; }
  float row(float y, float inverse_depth) const noexcept { return center_y - y * inverse_depth * focal_y; }
  // Where a direction meets the screen, in pixels from the corner. False when it points backward.
  bool project_direction(Vec3D direction, float &x, float &y) const noexcept {
    const Vec3D v = turn(direction);
    if(v.z < 0.01f) return false;
    x = column(v.x, 1.0f / v.z);
    y = row(v.y, 1.0f / v.z);
    return true;
  }
};

inline float length(Vec3D v) noexcept { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

// A position in turns as a 32-bit fraction, so wrapping around a repeating tile is free.
inline uint32_t turns(float value) noexcept {
  constexpr double one = 4294967296.0;
  return uint32_t(int64_t(double(value) * one));
}

}
