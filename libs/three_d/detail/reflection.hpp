#pragma once

#include "BlitPerspectiveSpan.hpp"
#include "BlitTexturedSpan.hpp"
#include "BlitTriangleSetup.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

// Shiny metal. Each corner of a triangle finds the place in a small picture of the surroundings that
// it mirrors, and the textured rasterizer draws that picture. A `Layer` adds a second part to the same
// pixels when a surface also shows its own colour or texture.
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
  // The corners of the first part, in the same order, before the rasterizer sorts them.
  const ::sdk::triangle_setup_detail::Corner *first = nullptr;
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
inline void add_span(const uint16_t *before, const uint16_t *after, uint16_t *frame, int count,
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

// A layer's planes over one triangle, set up like the rasterizer's own.
template<bool Affine>
class LayerSpans {
public:
  // Differences between the sorted corners and their third one, as the rasterizer has them.
  struct Setup {
    int order[3];
    float x2, dx02, dy02, dx12, dy12, inverse, q0, q1, q2;
  };
  LayerSpans(const Layer &layer, const Setup &setup) noexcept : picture(layer.picture), follow(layer.follow), x2(setup.x2) {
    const Layer::Corner &a = layer.corner[setup.order[0]], &b = layer.corner[setup.order[1]], &c = layer.corner[setup.order[2]];
    const auto plane = [&setup](float p, float q, float r) {
      const float pr = p - r, qr = q - r;
      return Plane{r, (pr * setup.dy12 - setup.dy02 * qr) * setup.inverse, (setup.dx02 * qr - pr * setup.dx12) * setup.inverse};
    };
    red = plane(a.r, b.r, c.r);
    green = plane(a.g, b.g, c.g);
    blue = plane(a.b, b.b, c.b);
    steps.r = static_cast<int32_t>(red.dx * (31.0f * 65536.0f));
    steps.g = static_cast<int32_t>(green.dx * (63.0f * 65536.0f));
    steps.b = static_cast<int32_t>(blue.dx * (31.0f * 65536.0f));
    if (!picture) return;
    if (follow) {
      // Over the eye distance, directions are linear on the screen, and their length does not matter.
      const float qa = 1.0f / layer.first[setup.order[0]].w, qb = 1.0f / layer.first[setup.order[1]].w, qc = 1.0f / layer.first[setup.order[2]].w;
      u = plane(a.to.x * qa, b.to.x * qb, c.to.x * qc);
      v = plane(a.to.y * qa, b.to.y * qb, c.to.y * qc);
      q = plane(a.to.z * qa, b.to.z * qb, c.to.z * qc);
      return;
    }
    constexpr float width = float(picture_width), height = float(picture_height);
    u = plane(a.place.u * width * setup.q0, b.place.u * width * setup.q1, c.place.u * width * setup.q2);
    v = plane(a.place.v * height * setup.q0, b.place.v * height * setup.q1, c.place.v * height * setup.q2);
    q = plane(setup.q0, setup.q1, setup.q2);
  }

  // One row that starts at pixel `x`; `down` is its centre below the third corner.
  void row(const uint16_t *before, const uint16_t *after, uint16_t *frame, int x, float down, int count) const noexcept {
    using namespace textured_span_detail;
    const float across = static_cast<float>(x) + 0.5f - x2;
    State state{};
    Steps step = steps;
    const Texture texture{picture, picture_shift, uint32_t(picture_width - 1), uint32_t(picture_height - 1)};
    perspective_span_detail::gradient_origin(state.r, state.g, state.b, red.at, green.at, blue.at,
        red.dx, green.dx, blue.dx, red.dy, green.dy, blue.dy, across, down);
    if (!picture) return add_span<false>(before, after, frame, count, state, step, texture);
    if (Affine && !follow) {
      state.u = fixed(u.value(across, down));
      state.v = fixed(v.value(across, down));
      step.u = static_cast<int32_t>(u.dx * 65536.0f);
      step.v = static_cast<int32_t>(v.dx * 65536.0f);
      return add_span<true>(before, after, frame, count, state, step, texture);
    }
    // The picture is soft, so unlike a texture it can take straight steps between exact places. The last
    // one ends on the row's last pixel: beyond a grazing edge the plane may already have left the eye.
    const float last = across + static_cast<float>(count - 1);
    float from = across;
    Place place = at(from, down);
    while (count > 0) {
      const int run = std::min(count, 16);
      const float span = count > 16 ? 16.0f : std::max(last - from, 1.0f);
      from = count > 16 ? from + 16.0f : last;
      Place next = at(from, down);
      if (follow) approach(next, place, float(picture_width));
      const float share = span == 16.0f ? 65536.0f / 16.0f : 65536.0f / span;
      state.u = fixed(place.u);
      state.v = fixed(place.v);
      step.u = static_cast<int32_t>((next.u - place.u) * share);
      step.v = static_cast<int32_t>((next.v - place.v) * share);
      add_span<true>(before, after, frame, run, state, step, texture);
      place = next;
      before += run;
      after += run;
      frame += run;
      count -= run;
    }
  }

private:
  struct Plane {
    float at = 0, dx = 0, dy = 0;
    float value(float across, float down) const noexcept { return at + across * dx + down * dy; }
  };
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
  const uint16_t *picture;
  bool follow;
  float x2;
  // `u`, `v` and `q` hold the direction's x, y and z while following it.
  Plane red, green, blue, u, v, q;
  textured_span_detail::Steps steps{};
};

}
