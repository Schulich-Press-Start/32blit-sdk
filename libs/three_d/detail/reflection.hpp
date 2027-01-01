#pragma once

#include "BlitPerspectiveSpan.hpp"
#include "BlitTexturedSpan.hpp"
#include "BlitTriangleSetup.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

// Shiny metal. Each corner of a triangle finds the place in a small picture of the surroundings that
// it mirrors, and the textured rasterizer draws that picture. When a surface also shows its own colour
// or texture, a `LayerPass` adds the second part to the pixels that the rasterizer drew, so the
// rasterizer itself knows nothing of reflections.
namespace sdk::reflection_detail {

// The picture unrolls the directions around an object: columns go once around the horizon and rows go
// from straight up to straight down. A level line stays level between two corners, so the horizon keeps
// its shape on coarse meshes, and the only places where columns meet are the two poles.
inline constexpr int picture_width = 128, picture_height = 64;
inline constexpr uint32_t picture_shift = 7;
// The outer half texels at the poles are never crossed, so rows need no clamp.
inline constexpr float half_rows = 0.5f - 0.5f / float(picture_height);

// A direction of any length.
struct Direction {
  float x, y, z;
};
// A place in the picture; 0 to 1 covers it once.
struct Place {
  float u, v;
};

// What the surface point `x, y, z`, measured from the eye, mirrors, as long as its distance. On a flat
// surface this is linear in the point. The normal has unit length; its sign does not matter, so the
// back of a surface works too.
inline Direction mirrored(float x, float y, float z, float normal_x, float normal_y, float normal_z) noexcept {
  const float twice = 2.0f * (x * normal_x + y * normal_y + z * normal_z);
  return {x - twice * normal_x, y - twice * normal_y, z - twice * normal_z};
}
inline Place place_of(Direction to) noexcept {
  const float x = to.x, y = to.y, z = to.z;
  const float length = std::sqrt(x * x + y * y + z * z) + 1e-12f;
  // |x| + |z| instead of an angle: it needs one division, and the picture is stored to match.
  const float across = std::fabs(x) + std::fabs(z) + 1e-6f * length;
  const float inverse = 1.0f / (length * across);
  const float turn = x * inverse * length;
  return {(z < 0.0f ? 2.0f - turn : turn) * 0.25f, 0.5f - y * inverse * across * half_rows};
}

// The unit direction through a texel, which undoes place_of().
inline Direction texel_direction(float column, float row) noexcept {
  const float quarter = (column + 0.5f) * (4.0f / float(picture_width));
  const float turn = quarter < 1.0f ? quarter : quarter < 3.0f ? 2.0f - quarter : quarter - 4.0f;
  const float depth = (quarter < 1.0f || quarter >= 3.0f ? 1.0f : -1.0f) * (1.0f - std::fabs(turn));
  const float y = std::clamp((0.5f - (row + 0.5f) / float(picture_height)) / half_rows, -1.0f, 1.0f);
  const float flat = std::sqrt((1.0f - y * y) / (turn * turn + depth * depth));
  return {turn * flat, y, depth * flat};
}

// Takes the short way from one place to the next around a picture of this width.
inline void approach(Place &place, const Place &from, float width = 1.0f) noexcept {
  if (place.u - from.u > 0.5f * width) place.u -= width;
  else if (place.u - from.u < -0.5f * width) place.u += width;
}

// Places between the corners are only close to the truth while the corners mirror similar directions. On a
// wall seen from nearby they do not, so a triangle that is large on the screen and wider than about 25
// degrees finds its places again every 16 pixels.
inline constexpr float wide_pixels = 40.0f;
inline bool wide(const Direction (&to)[3]) noexcept {
  const auto apart = [](const Direction &a, const Direction &b) {
    const float together = a.x * b.x + a.y * b.y + a.z * b.z;
    const float sizes = (a.x * a.x + a.y * a.y + a.z * a.z) * (b.x * b.x + b.y * b.y + b.z * b.z);
    return together < 0.0f || together * together < 0.82f * sizes;
  };
  return apart(to[0], to[1]) || apart(to[1], to[2]) || apart(to[2], to[0]);
}

// A second part of the same triangle, added to the pixels the first one drew. `picture` is null for a
// plain colour. Light is 0 to 1 and already holds the part's share; with the first part's it stays
// within 1, so the sum only ever leaves a channel's range by rounding.
struct Layer {
  struct Corner {
    float r, g, b;
    Place place;
    Direction to;
  };
  const uint16_t *picture = nullptr;
  // Follow `to` along each row instead of stepping straight between the corners' places.
  bool follow = false;
  Corner corner[3]{};
};

// Channel by channel, without passing into the next one.
inline uint16_t add_color(uint16_t a, uint16_t b) noexcept {
  const uint32_t high = std::min<uint32_t>((a & 0xf800u) + (b & 0xf800u), 0xf800u);
  const uint32_t middle = std::min<uint32_t>((a & 0x07e0u) + (b & 0x07e0u), 0x07e0u);
  const uint32_t low = std::min<uint32_t>((a & 0x001fu) + (b & 0x001fu), 0x001fu);
  return static_cast<uint16_t>(high | middle | low);
}

// Adds lit texels, or plain light, where the first part changed the depth. Drawing always makes depth
// larger, so this finds its pixels exactly, whatever filter or cutout it used.
template<bool Textured>
BLIT3D_ALWAYS_INLINE void add_span(const uint16_t *before, const uint16_t *after, uint16_t *frame, int count,
                     textured_span_detail::State &state, const textured_span_detail::Steps &steps,
                     const textured_span_detail::Texture &texture) noexcept {
  using namespace textured_span_detail;
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
  const mapped_span_detail::FixedAddresses addresses{state, steps, texture};
  for (; count >= 4; count -= 4, before += 4, after += 4, frame += 4) {
    const uint16x4_t same = vceq_u16(vld1_u16(before), vld1_u16(after));
    if (vget_lane_u64(vreinterpret_u64_u16(same), 0) != UINT64_MAX) {
      const uint16x4_t texels = Textured ? addresses.texels() : vdup_n_u16(0xffff);
      const uint16x4_t light = light_gradient4(texels, state, steps), old = vld1_u16(frame);
      const uint16x4_t high = vdup_n_u16(0xf800), middle = vdup_n_u16(0xfc00);
      const uint16x4_t sum_high = vand_u16(vqadd_u16(vand_u16(old, high), vand_u16(light, high)), high);
      const uint16x4_t sum_middle = vand_u16(vqadd_u16(vand_u16(vshl_n_u16(old, 5), middle),
                                                     vand_u16(vshl_n_u16(light, 5), middle)), middle);
      const uint16x4_t sum_low = vqadd_u16(vshl_n_u16(old, 11), vshl_n_u16(light, 11));
      const uint16x4_t sum = vsri_n_u16(vsri_n_u16(sum_high, sum_middle, 5), sum_low, 11);
      vst1_u16(frame, vbsl_u16(same, old, sum));
    }
    advance<false>(state, steps, 4);
  }
#endif
  for (; count > 0; --count, ++before, ++after, ++frame) {
    if (*before != *after) {
      const uint16_t texel = Textured ? texture.data[texture_address(state.u, state.v, texture)] : uint16_t(0xffff);
      *frame = add_color(*frame, light_gradient(texel, state));
    }
    advance<false>(state, steps);
  }
}

// Draws a second part over one triangle: keep the depth below it, draw the first part, then add.
class LayerPass {
public:
  using Corner = ::sdk::triangle_setup_detail::Corner;
  // What `kept` must hold for a band: every pixel, and three numbers for each row.
  static constexpr size_t kept_size(int width, int height) noexcept { return size_t(width + 3) * size_t(height); }

  // Copies the depth of the triangle's rows. `corners` are the first part's. False for a triangle too
  // thin to draw, which the rasterizer rejects as well.
  BLIT3D_ALWAYS_INLINE bool keep(const Corner (&corners)[3], const uint16_t *depth, int width, int height, uint16_t *kept) noexcept {
    namespace setup = ::sdk::triangle_setup_detail;
    first = corners;
    c0 = &corners[0], c1 = &corners[1], c2 = &corners[2];
    begin = end = kept;
    stride = width;
    setup::sort_by_y(c0, c1, c2);
    const setup::Rows rows = setup::covered_rows(*c0, *c1, *c2, height);
    if (rows.top == rows.bottom) return true;
    determinant = (c0->x - c2->x) * (c1->y - c2->y) - (c0->y - c2->y) * (c1->x - c2->x);
    if (std::fabs(determinant) < 1e-6f) return false;
    ::sdk::raster_detail::rasterize_rows(rows.top < rows.middle, rows.top, rows.middle,
        rows.middle < rows.bottom, rows.middle, rows.bottom, c0->x, c0->y, c1->x, c1->y, c2->x, c2->y, width,
        [&](int y, int16_t left, int16_t right) {
          const int count = right - left + 1;
          end[0] = static_cast<uint16_t>(y);
          end[1] = static_cast<uint16_t>(left);
          end[2] = static_cast<uint16_t>(count);
          std::memcpy(end + 3, depth + size_t(y) * size_t(width) + left, size_t(count) * sizeof(uint16_t));
          end += 3 + count;
        });
    return true;
  }
  bool empty() const noexcept { return begin == end; }

  BLIT3D_ALWAYS_INLINE void add(const Layer &layer, bool straight, const uint16_t *depth, uint16_t *frame) noexcept {
    prepare(layer, straight);
    for (const uint16_t *at = begin; at != end; at += 3 + at[2]) {
      const size_t index = size_t(at[0]) * size_t(stride) + at[1];
      row(at + 3, depth + index, frame + index, at[1], static_cast<float>(at[0]) + 0.5f - c2->y, at[2]);
    }
  }

private:
  struct Plane {
    float at = 0, dx = 0, dy = 0;
    float value(float across, float down) const noexcept { return at + across * dx + down * dy; }
  };

  // Planes over the triangle, set up like the rasterizer's own.
  BLIT3D_ALWAYS_INLINE void prepare(const Layer &layer, bool straight) noexcept {
    picture = layer.picture;
    follow = layer.follow;
    affine = straight;
    const Layer::Corner &a = layer.corner[c0 - first], &b = layer.corner[c1 - first], &c = layer.corner[c2 - first];
    const float dx02 = c0->x - c2->x, dy02 = c0->y - c2->y, dx12 = c1->x - c2->x, dy12 = c1->y - c2->y;
    const float inverse = 1.0f / determinant;
    const auto plane = [&](float p, float q, float r) {
      const float pr = p - r, qr = q - r;
      return Plane{r, (pr * dy12 - dy02 * qr) * inverse, (dx02 * qr - pr * dx12) * inverse};
    };
    red = plane(a.r, b.r, c.r);
    green = plane(a.g, b.g, c.g);
    blue = plane(a.b, b.b, c.b);
    steps.r = static_cast<int32_t>(red.dx * (31.0f * 65536.0f));
    steps.g = static_cast<int32_t>(green.dx * (63.0f * 65536.0f));
    steps.b = static_cast<int32_t>(blue.dx * (31.0f * 65536.0f));
    if (!picture) return;
    const bool flat = affine && !follow;
    const float qa = flat ? 1.0f : 1.0f / c0->w, qb = flat ? 1.0f : 1.0f / c1->w, qc = flat ? 1.0f : 1.0f / c2->w;
    if (follow) {
      // Over the eye distance, directions are linear on the screen, and their length does not matter.
      u = plane(a.to.x * qa, b.to.x * qb, c.to.x * qc);
      v = plane(a.to.y * qa, b.to.y * qb, c.to.y * qc);
      q = plane(a.to.z * qa, b.to.z * qb, c.to.z * qc);
      return;
    }
    constexpr float width = float(picture_width), height = float(picture_height);
    u = plane(a.place.u * width * qa, b.place.u * width * qb, c.place.u * width * qc);
    v = plane(a.place.v * height * qa, b.place.v * height * qb, c.place.v * height * qc);
    q = plane(qa, qb, qc);
  }

  // One row that starts at pixel `x`; `down` is its centre below the third corner.
  BLIT3D_ALWAYS_INLINE void row(const uint16_t *before, const uint16_t *after, uint16_t *frame, int x, float down, int count) const noexcept {
    using namespace textured_span_detail;
    const float across = static_cast<float>(x) + 0.5f - c2->x;
    State state{};
    Steps step = steps;
    const Texture texture{picture, picture_shift, uint32_t(picture_width - 1), uint32_t(picture_height - 1)};
    perspective_span_detail::gradient_origin(state.r, state.g, state.b, red.at, green.at, blue.at,
        red.dx, green.dx, blue.dx, red.dy, green.dy, blue.dy, across, down);
    if (!picture) return add_span<false>(before, after, frame, count, state, step, texture);
    const bool straight = affine && !follow;
    // The picture is soft, so unlike a texture it can take straight steps between exact places. The last
    // one ends on the row's last pixel: beyond a grazing edge the plane may already have left the eye.
    const float last = across + static_cast<float>(count - 1);
    float from = across;
    Place place = at(from, down);
    while (count > 0) {
      int run = count;
      state.u = fixed(place.u);
      state.v = fixed(place.v);
      if (straight) {
        step.u = static_cast<int32_t>(u.dx * 65536.0f);
        step.v = static_cast<int32_t>(v.dx * 65536.0f);
      } else {
        run = std::min(count, 16);
        const float span = count > 16 ? 16.0f : std::max(last - from, 1.0f);
        from = count > 16 ? from + 16.0f : last;
        Place next = at(from, down);
        if (follow) approach(next, place, float(picture_width));
        const float share = span == 16.0f ? 65536.0f / 16.0f : 65536.0f / span;
        step.u = static_cast<int32_t>((next.u - place.u) * share);
        step.v = static_cast<int32_t>((next.v - place.v) * share);
        place = next;
      }
      add_span<true>(before, after, frame, run, state, step, texture);
      before += run;
      after += run;
      frame += run;
      count -= run;
    }
  }

  // A place in texels.
  Place at(float across, float down) const noexcept {
    if (follow) {
      const Place place = place_of({u.value(across, down), v.value(across, down), q.value(across, down)});
      return {place.u * picture_width, place.v * picture_height};
    }
    const float scale = 1.0f / q.value(across, down);
    return {u.value(across, down) * scale, v.value(across, down) * scale};
  }
  // Places stay within a few pictures, so they fit easily.
  static int32_t fixed(float texels) noexcept { return perspective_span_detail::fixed_coordinate(texels, float(picture_width)); }
  const Corner *first = nullptr, *c0 = nullptr, *c1 = nullptr, *c2 = nullptr;
  // Each row's number, first pixel and pixel count, then its depths.
  uint16_t *begin = nullptr, *end = nullptr;
  int stride = 0;
  float determinant = 0;
  const uint16_t *picture = nullptr;
  bool follow = false, affine = false;
  // `u`, `v` and `q` hold the direction's x, y and z while following it.
  Plane red, green, blue, u, v, q;
  textured_span_detail::Steps steps{};
};

}
