#pragma once

#include "../three_d.hpp"
#include "shadow_mask.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sdk::shadow_detail {

// One RoundShadow3DValue as the camera sees it. A position on the disc is u and v from -1 to 1 along
// two directions in its plane, and u / w, v / w and 1 / w are linear on the screen. So is the depth
// the renderer stores, 1 / w times a constant, which is why all three are kept multiplied by it.
// Every pixel then tells where it lies on the disc and how deep the plane is there. For a flat camera w is 1, and
// the depth is a fourth number that is linear on the screen.
class RoundShadow {
public:
  // Returns false when nothing of the disc can be seen. Matrices are column-major, as Pip3D stores them. `flat` is
  // null for a perspective camera; the last two distances then mean nothing, and `eye` is one far behind the camera.
  bool set(const float *m, Vec3D eye, const RoundShadow3DValue &value, int width, int height, float near_plane,
           float depth_scale, const FlatDepth *flat = nullptr) noexcept {
    flat_ = flat;
    if(flat) {
      near_plane = 0.5f;
      depth_scale = 1;
    }
    const auto wide = [](float number) { return double(number); };
    double normal[3] = {wide(value.normal.x), wide(value.normal.y), wide(value.normal.z)};
    const double length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
    if(!(length > 0)) return false;
    for(double &part : normal) part /= length;
    const double center[3] = {wide(value.position.x), wide(value.position.y), wide(value.position.z)};
    // From below, the surface itself hides its top.
    if(!((wide(eye.x) - center[0]) * normal[0] + (wide(eye.y) - center[1]) * normal[1] + (wide(eye.z) - center[2]) * normal[2] > 0)) return false;
    // Two directions across the plane, starting from whichever axis is further from the normal.
    const double radius = wide(value.radius);
    double across[3], along[3];
    if(std::fabs(normal[1]) > std::fabs(normal[0])) { across[0] = normal[1]; across[1] = -normal[0]; across[2] = 0; }
    else { across[0] = normal[2]; across[1] = 0; across[2] = -normal[0]; }
    const double across_length = std::sqrt(across[0] * across[0] + across[1] * across[1] + across[2] * across[2]);
    for(double &part : across) part *= radius / across_length;
    along[0] = normal[1] * across[2] - normal[2] * across[1];
    along[1] = normal[2] * across[0] - normal[0] * across[2];
    along[2] = normal[0] * across[1] - normal[1] * across[0];

    // Screen x * w, screen y * w and w for (u, v, 1), one row each.
    const auto clip = [&](int row, const double *direction, double constant) {
      return wide(m[row]) * direction[0] + wide(m[4 + row]) * direction[1] + wide(m[8 + row]) * direction[2] + constant * wide(m[12 + row]);
    };
    static constexpr double half = 0.5;
    const double half_width = width * half, half_height = height * half;
    const double *const columns[3] = {across, along, center};
    double h[3][3];
    for(int column = 0; column < 3; ++column) {
      const double constant = column == 2 ? 1 : 0;
      const double w = clip(3, columns[column], constant);
      h[0][column] = half_width * (w + clip(0, columns[column], constant));
      h[1][column] = half_height * (w - clip(1, columns[column], constant));
      h[2][column] = w;
    }

    // The square around the disc gives the rows and columns it can touch.
    clipped_ = false;
    bool in_front = false;
    double low_x = width, high_x = 0, low_y = height, high_y = 0;
    for(int corner = 0; corner < 4; ++corner) {
      const double u = corner & 1 ? 1 : -1, v = corner & 2 ? 1 : -1;
      const double w = h[2][0] * u + h[2][1] * v + h[2][2];
      if(w < wide(near_plane)) { clipped_ = true; continue; }
      in_front = true;
      const double x = (h[0][0] * u + h[0][1] * v + h[0][2]) / w, y = (h[1][0] * u + h[1][1] * v + h[1][2]) / w;
      low_x = std::min(low_x, x); high_x = std::max(high_x, x);
      low_y = std::min(low_y, y); high_y = std::max(high_y, y);
    }
    if(!in_front) return false;
    if(clipped_) { low_x = low_y = 0; high_x = width; high_y = height; }
    left_ = int(std::max(low_x, double(0)));
    right_ = int(std::ceil(std::min(high_x, double(width))));
    top_ = int(std::max(low_y, double(0)));
    bottom_ = int(std::ceil(std::min(high_y, double(height))));
    if(left_ >= right_ || top_ >= bottom_) return false;

    const double determinant = h[0][0] * (h[1][1] * h[2][2] - h[1][2] * h[2][1]) - h[0][1] * (h[1][0] * h[2][2] - h[1][2] * h[2][0]) +
                               h[0][2] * (h[1][0] * h[2][1] - h[1][1] * h[2][0]);
    const double scale = wide(depth_scale) / determinant;
    const auto inverse_row = [&](const double *a, const double *b) {
      // The cross product of the two columns that are not this row's.
      const double x = (a[1] * b[2] - a[2] * b[1]) * scale, y = (a[2] * b[0] - a[0] * b[2]) * scale, constant = (a[0] * b[1] - a[1] * b[0]) * scale;
      return Linear{constant + half * (x + y), x, y};
    };
    double column[3][3];
    for(int i = 0; i < 3; ++i) for(int j = 0; j < 3; ++j) column[i][j] = h[j][i];
    u_ = inverse_row(column[1], column[2]);
    v_ = inverse_row(column[2], column[0]);
    depth_ = inverse_row(column[0], column[1]);
    // Far beyond anything a visible disc needs, and false for a plane seen exactly from its edge.
    constexpr double limit = 1e12;
    if(flat) {
      const auto along_depth = [&](const double *p) { return wide(flat->x) * p[0] + wide(flat->y) * p[1] + wide(flat->z) * p[2]; };
      const double by_u = along_depth(across), by_v = along_depth(along), middle = along_depth(center) + wide(flat->constant);
      ground_ = {middle + u_.origin * by_u + v_.origin * by_v, u_.dx * by_u + v_.dx * by_v, u_.dy * by_u + v_.dy * by_v};
      if(!ground_.within(limit)) return false;
    }
    return u_.within(limit) && v_.within(limit) && depth_.within(limit);
  }

  int top() const noexcept { return top_; }
  int bottom() const noexcept { return bottom_; }

  // `color` is in the channel order of `pixels`. `depth` and `pixels` start at screen row `band_top`.
  template<int Width>
  void draw(const uint16_t *depth, uint16_t *pixels, int band_top, int rows, uint16_t color, float opacity) const noexcept {
    if(flat_) draw_rows<Width, true>(depth, pixels, band_top, rows, color, opacity);
    else draw_rows<Width, false>(depth, pixels, band_top, rows, color, opacity);
  }

  // Darkness of the disc at a squared distance from its centre, 1 in the middle and 0 from the edge on.
  static float falloff(float squared) noexcept {
    const float inside = std::max(1 - squared, 0.0f);
    return inside * inside * (3 - 2 * inside);
  }

private:
  template<int Width, bool Flat>
  void draw_rows(const uint16_t *depth, uint16_t *pixels, int band_top, int rows, uint16_t color, float opacity) const noexcept {
    static_assert(Width % 8 == 0);
    const float strength = opacity * 64;
    const int first = std::max(top_, band_top), last = std::min(bottom_, band_top + rows);
    for(int y = first; y < last; ++y) {
      const size_t row = size_t(y - band_top) * Width;
      draw_row<Flat>(depth + row, pixels + row, y, Width, color, strength);
    }
  }

  struct Linear {
    double origin = 0, dx = 0, dy = 0;
    double at_row(int y) const noexcept { return origin + dy * y; }
    bool within(double limit) const noexcept { return std::fabs(origin) < limit && std::fabs(dx) < limit && std::fabs(dy) < limit; }
  };

  template<bool Flat>
  void draw_row(const uint16_t *depth, uint16_t *pixels, int y, int width, uint16_t color, float strength) const noexcept {
    const double u = u_.at_row(y), v = v_.at_row(y), d = depth_.at_row(y);
    int begin = left_, end = right_;
    if(clipped_) {
      // Part of the plane is behind the camera: keep the side where its depth is one that can be stored.
      if(depth_.dx == 0) { if(d < 1) return; }
      else {
        const double edge = std::clamp((1 - d) / depth_.dx, double(0), double(width));
        if(depth_.dx > 0) begin = std::max(begin, int(std::ceil(edge)));
        else end = std::min(end, int(edge) + 1);
      }
    } else {
      // The disc is where u*u + v*v < w*w, which is between two columns of this row.
      const double a = u_.dx * u_.dx + v_.dx * v_.dx - depth_.dx * depth_.dx;
      const double b = u * u_.dx + v * v_.dx - d * depth_.dx;
      const double c = u * u + v * v - d * d;
      const double inside = b * b - a * c;
      if(!(inside > 0)) return;
      if(a > 0) {
        const double root = std::sqrt(inside);
        begin = std::max(begin, int(std::ceil(std::clamp((-b - root) / a, double(0), double(width)))));
        end = std::min(end, int(std::clamp((-b + root) / a, double(-1), double(width))) + 1);
      }
    }
    if(begin >= end) return;
    const float u0 = float(u), v0 = float(v), d0 = float(d);
    const float ground0 = float(ground_.at_row(y)), ground_x = float(ground_.dx);
    const float ux = float(u_.dx), vx = float(v_.dx), dx = float(depth_.dx);
#if BLIT3D_SHADOW_NEON
    static constexpr float ramp_values[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    const float32x4_t ramp_low = vld1q_f32(ramp_values), ramp_high = vld1q_f32(ramp_values + 4);
    const float32x4_t one = vdupq_n_f32(1), zero = vdupq_n_f32(0), three = vdupq_n_f32(3), half = vdupq_n_f32(0.5f);
    const uint16x8_t red = vdupq_n_u16(color >> 11), green = vdupq_n_u16(color >> 5 & 63), blue = vdupq_n_u16(color & 31);
    const auto weigh = [&](float32x4_t x, int32x4_t &ground) {
      const float32x4_t plane = Flat ? vmlaq_n_f32(vdupq_n_f32(ground0), x, ground_x) : vmlaq_n_f32(vdupq_n_f32(d0), x, dx);
      const float32x4_t pu = vmlaq_n_f32(vdupq_n_f32(u0), x, ux), pv = vmlaq_n_f32(vdupq_n_f32(v0), x, vx);
      ground = vcvtq_s32_f32(plane);
      float32x4_t inverse = one;
      if constexpr(!Flat) {
        const float32x4_t square = vmulq_f32(plane, plane);
        inverse = vrecpeq_f32(square);
        inverse = vmulq_f32(inverse, vrecpsq_f32(square, inverse));
      }
      const float32x4_t inside = vmaxq_f32(vsubq_f32(one, vmulq_f32(vmlaq_f32(vmulq_f32(pu, pu), pv, pv), inverse)), zero);
      const float32x4_t curve = vmulq_f32(vmulq_f32(inside, inside), vmlsq_n_f32(three, inside, 2));
      return vcvtq_s32_f32(vmlaq_n_f32(half, curve, strength));
    };
    // Whole groups never leave the row, and the falloff is 0 outside the disc.
    for(int x = begin & ~7; x < end; x += 8) {
      const float32x4_t start = vdupq_n_f32(float(x));
      int32x4_t ground_low, ground_high;
      const int32x4_t weight_low = weigh(vaddq_f32(start, ramp_low), ground_low), weight_high = weigh(vaddq_f32(start, ramp_high), ground_high);
      const uint16x8_t write = on_surface<Flat>(vreinterpretq_s16_u16(vld1q_u16(depth + x)),
                                          vmaxq_s16(vcombine_s16(vqmovn_s32(ground_low), vqmovn_s32(ground_high)), vdupq_n_s16(0)));
      if(!vget_lane_u64(vreinterpret_u64_u8(vmovn_u16(write)), 0)) continue;
      const uint16x8_t weight = vreinterpretq_u16_s16(vcombine_s16(vmovn_s32(weight_low), vmovn_s32(weight_high)));
      const uint16x8_t keep = vsubq_u16(vdupq_n_u16(64), weight), pixel = vld1q_u16(pixels + x);
      const uint16x8_t r = vmlaq_u16(vmulq_u16(red, weight), vshrq_n_u16(pixel, 11), keep);
      const uint16x8_t g = vmlaq_u16(vmulq_u16(green, weight), vandq_u16(vshrq_n_u16(pixel, 5), vdupq_n_u16(63)), keep);
      const uint16x8_t b = vmlaq_u16(vmulq_u16(blue, weight), vandq_u16(pixel, vdupq_n_u16(31)), keep);
      vst1q_u16(pixels + x, vbslq_u16(write, pack_64ths(r, g, b), pixel));
    }
#else
    for(int x = begin; x < end; ++x) {
      const float column = float(x), plane = d0 + column * dx;
      if(!on_surface<Flat>(depth[x], std::max(int(Flat ? ground0 + column * ground_x : plane), 0))) continue;
      const float pu = u0 + column * ux, pv = v0 + column * vx;
      const uint32_t weight = uint32_t(falloff((pu * pu + pv * pv) / (plane * plane)) * strength + 0.5f), keep = 64 - weight;
      const uint32_t pixel = pixels[x];
      pixels[x] = uint16_t((((pixel & 0xf81fu) * keep + (color & 0xf81fu) * weight) >> 6 & 0xf81fu) |
                           (((pixel & 0x07e0u) * keep + (color & 0x07e0u) * weight) >> 6 & 0x07e0u));
    }
#endif
  }

  Linear u_, v_, depth_, ground_;
  bool flat_ = false;
  int left_ = 0, right_ = 0, top_ = 0, bottom_ = 0;
  // Some of the disc is nearer than the near plane, so its outline is not an ellipse.
  bool clipped_ = false;
};

}
