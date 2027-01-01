#pragma once

#include "BlitPixelArtSampling.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

// The renderer's billboard rasterizer as it was before spans were specialized: one plain loop that
// tests, samples, tints and blends every pixel on its own. Tests and benchmarks compare against it.
namespace billboard_reference {

struct Corner {
  float x, y, z, u, v, w;
};
struct Look {
  const uint16_t *pixels;
  const uint8_t *alpha;
  int shift_u, shift_v;
  int source_x, source_y, source_width, source_height;
  float red, green, blue;
  uint8_t opacity, cutoff;
  bool blend, pixel_art;
};
struct Target {
  uint16_t *frame, *depth;
  int width, height;
};
struct Row {
  float q, u, v;
  float q_dx, u_dx, v_dx, q_dy, u_dy, v_dy;
  float depth_row, depth_dx, x_origin;
  uint32_t red, green, blue;
};

inline void draw_row(const Look &look, Row row, int first, int last, uint16_t *depth, uint16_t *frame) {
  const int min_u = look.source_x, min_v = look.source_y;
  const int max_u = look.source_x + look.source_width - 1, max_v = look.source_y + look.source_height - 1;
  for(int x = first; x <= last; ++x, ++depth, ++frame) {
    if(row.q > 0.0f && std::isfinite(row.q)) {
      const float inverse = 1.0f / row.q, u = row.u * inverse, v = row.v * inverse;
      if(std::isfinite(u) && std::isfinite(v)) {
        uint32_t texel, alpha;
        if(look.pixel_art) {
          const float width = std::clamp(std::fabs((row.u_dx - u * row.q_dx) * inverse) +
              std::fabs((row.u_dy - u * row.q_dy) * inverse), 1e-6f, 1.0f);
          const float height = std::clamp(std::fabs((row.v_dx - v * row.q_dx) * inverse) +
              std::fabs((row.v_dy - v * row.q_dy) * inverse), 1e-6f, 1.0f);
          const auto sample = sdk::pixel_art_detail::sample(look.pixels, look.alpha, uint16_t(1u << look.shift_u),
              min_u, min_v, max_u, max_v, u, v, width, height);
          texel = sample.color;
          alpha = sample.alpha;
        } else {
          const int column = int(std::floor(std::clamp(u, float(min_u), float(max_u))));
          const int line = int(std::floor(std::clamp(v, float(min_v), float(max_v))));
          const size_t index = (size_t(line) << look.shift_u) | size_t(column);
          texel = look.pixels[index];
          alpha = look.alpha ? look.alpha[index] : 255u;
        }
        const uint32_t cover = (alpha * look.opacity + 127u) / 255u;
        const float exact = row.depth_row + (float(x) + 0.5f - row.x_origin) * row.depth_dx;
        const uint16_t value = uint16_t(std::clamp(exact, 0.0f, 32766.0f));
        if(cover && (look.blend || cover >= look.cutoff) && value > (*depth & 0x7fff)) {
          const uint32_t red = (((texel >> 11) & 31u) * row.red + 15u) / 31u;
          const uint32_t green = (((texel >> 5) & 63u) * row.green + 31u) / 63u;
          const uint32_t blue = ((texel & 31u) * row.blue + 15u) / 31u;
          if(look.blend) {
            const uint32_t old = *frame, keep = 255u - cover;
            *frame = uint16_t(((((old >> 11) & 31u) * keep + red * cover + 127u) / 255u) << 11 |
                ((((old >> 5) & 63u) * keep + green * cover + 127u) / 255u) << 5 |
                (((old & 31u) * keep + blue * cover + 127u) / 255u));
          } else {
            *frame = uint16_t(red << 11 | green << 5 | blue);
            *depth = value;
          }
        }
      }
    }
    row.q += row.q_dx;
    row.u += row.u_dx;
    row.v += row.v_dx;
  }
}

inline void draw_triangle(Corner a, Corner b, Corner c, const Look &look, const Target &target) {
  if(a.y > b.y) std::swap(a, b);
  if(b.y > c.y) std::swap(b, c);
  if(a.y > b.y) std::swap(a, b);
  if(a.y == c.y || (a.x == b.x && b.x == c.x)) return;
  const float dx02 = a.x - c.x, dy12 = b.y - c.y, dy02 = a.y - c.y, dx12 = b.x - c.x;
  const float area = dx02 * dy12 - dy02 * dx12;
  if(std::fabs(area) < 1e-6f) return;
  const float inverse_area = 1.0f / area;
  const auto across = [&](float p, float q) { return (p * dy12 - dy02 * q) * inverse_area; };
  const auto down = [&](float p, float q) { return (dx02 * q - p * dx12) * inverse_area; };
  const float texture_width = float(1 << look.shift_u), texture_height = float(1 << look.shift_v);
  const float q0 = 1.0f / a.w, q1 = 1.0f / b.w, q2 = 1.0f / c.w;
  const float u0 = a.u * texture_width * q0, u1 = b.u * texture_width * q1, u2 = c.u * texture_width * q2;
  const float v0 = a.v * texture_height * q0, v1 = b.v * texture_height * q1, v2 = c.v * texture_height * q2;
  Row row{};
  row.q_dx = across(q0 - q2, q1 - q2), row.q_dy = down(q0 - q2, q1 - q2);
  row.u_dx = across(u0 - u2, u1 - u2), row.u_dy = down(u0 - u2, u1 - u2);
  row.v_dx = across(v0 - v2, v1 - v2), row.v_dy = down(v0 - v2, v1 - v2);
  row.depth_dx = across(a.z - c.z, b.z - c.z);
  const float depth_dy = down(a.z - c.z, b.z - c.z);
  row.x_origin = c.x;
  row.red = uint32_t(std::clamp(look.red, 0.0f, 1.0f) * 31.0f + 0.5f);
  row.green = uint32_t(std::clamp(look.green, 0.0f, 1.0f) * 63.0f + 0.5f);
  row.blue = uint32_t(std::clamp(look.blue, 0.0f, 1.0f) * 31.0f + 0.5f);
  if(row.green < 16u) row.green &= ~1u;

  const auto half = [&](const Corner &from, const Corner &to, int begin, int end) {
    const float long_height = c.y - a.y, short_height = to.y - from.y;
    const float long_slope = std::fabs(long_height) > 1e-6f ? (c.x - a.x) / long_height : 0.0f;
    const float short_slope = std::fabs(short_height) > 1e-6f ? (to.x - from.x) / short_height : 0.0f;
    float long_x = a.x + long_slope * (float(begin) + 0.5f - a.y);
    float short_x = from.x + short_slope * (float(begin) + 0.5f - from.y);
    for(int y = begin; y < end; ++y, long_x += long_slope, short_x += short_slope) {
      const int first = std::max(int(std::ceil(std::min(long_x, short_x) - 0.5f)), 0);
      const int last = std::min(int(std::ceil(std::max(long_x, short_x) - 0.5f)) - 1, target.width - 1);
      if(first > last) continue;
      const float py = float(y) + 0.5f - c.y, px = float(first) + 0.5f - c.x;
      row.depth_row = c.z + py * depth_dy;
      row.q = q2 + py * row.q_dy + px * row.q_dx;
      row.u = u2 + py * row.u_dy + px * row.u_dx;
      row.v = v2 + py * row.v_dy + px * row.v_dx;
      const size_t index = size_t(y) * size_t(target.width) + size_t(first);
      draw_row(look, row, first, last, target.depth + index, target.frame + index);
    }
  };
  const int top = int(std::ceil(a.y - 0.5f)), middle = int(std::ceil(b.y - 0.5f)), bottom = int(std::ceil(c.y - 0.5f));
  half(a, b, std::max(top, 0), std::min(middle, target.height));
  half(b, c, std::max(middle, 0), std::min(bottom, target.height));
}

}
