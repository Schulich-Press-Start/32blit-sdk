#pragma once

#include "../particle_list_3d.hpp"
#include "../vec3d_math.hpp"
// billboard_span.hpp, as the billboard patch stages it.
#include "BlitBillboardSpan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

// See-through pictures and mesh triangles of an effect, in perspective.
//
// A Face is a flat piece of one picture. Texture coordinates over eye depth, and 1 over eye depth itself,
// are linear on the screen over the whole plane, so a quad needs one setup instead of two triangles and
// clipping only has to cut its outline at the near plane. Faces that share an edge never overlap or leave a
// gap. Setup runs once per frame in picture coordinates, so bands and lanes cannot change a pixel.
namespace sdk::particle_detail {

// How a camera sees one picture.
struct FaceView {
  Vec3D eye, forward, right, up;
  float middle_x, middle_y, focal_x, focal_y, near_plane, far_plane;
  int width, height;
  // The part of the picture that the player sees.
  float shown_left, shown_top, shown_right, shown_bottom;

  Vec3D see(Vec3D point) const noexcept {
    const Vec3D from = vec3d_subtract(point, eye);
    const auto along = [&from](Vec3D axis) { return from.x * axis.x + from.y * axis.y + from.z * axis.z; };
    return {along(right), along(up), along(forward)};
  }
};

// The look of a face, before its place on the screen is known.
struct FacePaint {
  Texture3DView picture;
  int min_u, min_v, max_u, max_v;
  uint8_t high, middle, low, opacity, hide;
  bool swapped, wrap;
};

struct Face {
  static constexpr int most_corners = 5;
  billboard_span_detail::Surface surface;
  // Values at the point (surface.x_origin, origin_y).
  float q, u, v, depth, depth_dy, origin_y;
  float x[most_corners], y[most_corners];
  int16_t top, bottom;
  uint8_t corners;
};

// A corner seen from the camera, with its texel.
struct FaceCorner {
  Vec3D at;
  float u, v;
};

// Shown pixels inside an outline.
inline float shown_area(const Face &face, const FaceView &view) noexcept {
  float x[Face::most_corners + 4], y[Face::most_corners + 4], next_x[Face::most_corners + 4], next_y[Face::most_corners + 4];
  int count = face.corners;
  std::copy_n(face.x, count, x);
  std::copy_n(face.y, count, y);
  for(int side = 0; side < 4 && count; ++side) {
    const auto inside = [&](int i) {
      return side == 0 ? x[i] - view.shown_left : side == 1 ? view.shown_right - x[i] : side == 2 ? y[i] - view.shown_top : view.shown_bottom - y[i];
    };
    int kept = 0;
    for(int i = 0, last = count - 1; i < count; last = i++) {
      const float a = inside(last), b = inside(i);
      if((a < 0) != (b < 0)) {
        const float t = a / (a - b);
        next_x[kept] = x[last] + (x[i] - x[last]) * t;
        next_y[kept++] = y[last] + (y[i] - y[last]) * t;
      }
      if(b >= 0) {
        next_x[kept] = x[i];
        next_y[kept++] = y[i];
      }
    }
    count = kept;
    std::copy_n(next_x, count, x);
    std::copy_n(next_y, count, y);
  }
  float twice = 0;
  for(int i = 0, last = count - 1; i < count; last = i++) twice += x[last] * y[i] - x[i] * y[last];
  return std::fabs(twice) * .5f;
}

// Builds a face from three corners; `fourth` completes a parallelogram. False when nothing of it shows.
inline bool build_face(Face &face, const FaceView &view, const FacePaint &paint, const FaceCorner (&corner)[3], bool parallelogram) noexcept {
  const Vec3D a = vec3d_subtract(corner[1].at, corner[0].at), b = vec3d_subtract(corner[2].at, corner[0].at);
  const int count = parallelogram ? 4 : 3;
  Vec3D outline[4] = {corner[0].at, corner[1].at, corner[2].at, corner[2].at};
  if(parallelogram) outline[2] = {corner[1].at.x + b.x, corner[1].at.y + b.y, corner[1].at.z + b.z};

  // Cut at the near plane and project.
  face.corners = 0;
  float low_x = 1e9f, high_x = -1e9f, low_y = 1e9f, high_y = -1e9f, nearest = 1e30f;
  const auto add = [&](Vec3D at) {
    const float scale = 1 / at.z, x = view.middle_x + at.x * scale * view.focal_x, y = view.middle_y - at.y * scale * view.focal_y;
    face.x[face.corners] = x;
    face.y[face.corners++] = y;
    low_x = std::min(low_x, x);
    high_x = std::max(high_x, x);
    low_y = std::min(low_y, y);
    high_y = std::max(high_y, y);
    nearest = std::min(nearest, at.z);
  };
  for(int i = 0, last = count - 1; i < count; last = i++) {
    const Vec3D from = outline[last], to = outline[i];
    const bool from_shows = from.z >= view.near_plane, shows = to.z >= view.near_plane;
    if(from_shows != shows) {
      // Always from the visible end, so that two faces cut a shared edge at the same point.
      const Vec3D &front = from_shows ? from : to, &back = from_shows ? to : from;
      const float t = (front.z - view.near_plane) / (front.z - back.z);
      add({front.x + (back.x - front.x) * t, front.y + (back.y - front.y) * t, view.near_plane});
    }
    if(shows) add(to);
  }
  // Written so that values that are not finite fail.
  if(face.corners < 3 || nearest >= view.far_plane || !(high_x > 0 && low_x < float(view.width) && high_y > 0 && low_y < float(view.height)) ||
     !(high_x - low_x < 1e8f && high_y - low_y < 1e8f)) return false;
  face.top = int16_t(std::ceil(std::clamp(low_y - .5f, 0.0f, float(view.height))));
  face.bottom = int16_t(std::ceil(std::clamp(high_y - .5f, 0.0f, float(view.height))));
  if(face.top >= face.bottom) return false;

  // A screen point looks along d = (x, y, 1). With d = q corner + s a + t b, q is 1 / depth and s / q, t / q are
  // the place on the face, so the rows of the inverse of (corner, a, b) give all three.
  const Vec3D &p = corner[0].at;
  const auto cross = [](Vec3D l, Vec3D r, double (&out)[3]) {
    out[0] = double(l.y) * double(r.z) - double(l.z) * double(r.y);
    out[1] = double(l.z) * double(r.x) - double(l.x) * double(r.z);
    out[2] = double(l.x) * double(r.y) - double(l.y) * double(r.x);
  };
  double rows[3][3];
  cross(a, b, rows[0]);
  cross(b, p, rows[1]);
  cross(p, a, rows[2]);
  const double volume = double(p.x) * rows[0][0] + double(p.y) * rows[0][1] + double(p.z) * rows[0][2];
  const double reach = std::sqrt(vec3d_dot(a, a) * vec3d_dot(b, b) * vec3d_dot(p, p));
  // Seen from its edge.
  if(!(std::fabs(volume) > reach * double(1e-6f))) return false;
  const float left = std::max(low_x, 0.0f), right = std::min(high_x, float(view.width));
  const float origin_x = (left + right) * .5f, origin_y = float(face.top + face.bottom) * .5f;
  const double inverse = 1 / volume, step_x = inverse / double(view.focal_x), step_y = -inverse / double(view.focal_y);
  const double look_x = double(origin_x - view.middle_x) / double(view.focal_x), look_y = double(view.middle_y - origin_y) / double(view.focal_y);
  double at[3], dx[3], dy[3];
  for(int i = 0; i < 3; ++i) {
    at[i] = (rows[i][0] * look_x + rows[i][1] * look_y + rows[i][2]) * inverse;
    dx[i] = rows[i][0] * step_x;
    dy[i] = rows[i][1] * step_y;
  }
  float start_u = corner[0].u, start_v = corner[0].v;
  if(paint.wrap) {
    // Whole repeats do not show, so move every coordinate above zero.
    const auto lift = [&](float c0, float c1, float c2, int size) {
      const float lowest = std::min({c0, c1, c2, parallelogram ? c1 + c2 - c0 : c0});
      return c0 - std::floor(lowest / float(size)) * float(size);
    };
    start_u = lift(corner[0].u, corner[1].u, corner[2].u, paint.max_u + 1);
    start_v = lift(corner[0].v, corner[1].v, corner[2].v, paint.max_v + 1);
  }
  const auto texel = [](const double (&value)[3], float start, float along_a, float along_b) {
    return float(value[0] * double(start) + value[1] * double(along_a) + value[2] * double(along_b));
  };
  const float ua = corner[1].u - corner[0].u, ub = corner[2].u - corner[0].u, va = corner[1].v - corner[0].v, vb = corner[2].v - corner[0].v;
  auto &surface = face.surface;
  surface = {};
  face.q = float(at[0]);
  surface.q_dx = float(dx[0]);
  surface.q_dy = float(dy[0]);
  face.u = texel(at, start_u, ua, ub);
  surface.u_dx = texel(dx, start_u, ua, ub);
  surface.u_dy = texel(dy, start_u, ua, ub);
  face.v = texel(at, start_v, va, vb);
  surface.v_dx = texel(dx, start_v, va, vb);
  surface.v_dy = texel(dy, start_v, va, vb);
  const float depth = billboard_span_detail::depth_limit * view.near_plane;
  face.depth = depth * face.q;
  surface.depth_dx = depth * surface.q_dx;
  face.depth_dy = depth * surface.q_dy;
  surface.x_origin = origin_x;
  face.origin_y = origin_y;
  surface.pixels = paint.picture.pixels;
  surface.alpha = paint.picture.alpha;
  while((1u << surface.shift) < paint.picture.width) ++surface.shift;
  surface.min_u = paint.min_u;
  surface.min_v = paint.min_v;
  surface.max_u = paint.max_u;
  surface.max_v = paint.max_v;
  surface.red = paint.high;
  surface.green = paint.middle;
  surface.blue = paint.low;
  surface.opacity = paint.opacity;
  surface.hide = paint.hide;
  surface.swapped = paint.swapped;
  surface.wrap = paint.wrap;
  return billboard_span_detail::prepare(surface, true, face.q, face.u, face.v, (right - left) * .5f, float(face.bottom - face.top) * .5f) &&
         surface.lowest_alpha <= 255;
}

// Draws the rows [top, bottom) of a face. `frame` and `depth` are the picture's row `first_row`.
inline void draw_face(const Face &face, uint16_t *frame, size_t frame_stride, const uint16_t *depth, size_t depth_stride, int first_row, int top,
                      int bottom, int width, uint16_t depth_offset) noexcept {
  namespace spans = billboard_span_detail;
  top = std::max(top, int(face.top));
  bottom = std::min(bottom, int(face.bottom));
  if(top >= bottom) return;
  auto surface = face.surface;
  surface.depth_offset = depth_offset;
  struct Edge {
    float top, bottom, x, slope;
  } edges[Face::most_corners];
  for(int i = 0, last = face.corners - 1; i < face.corners; last = i++) {
    const bool down = face.y[last] < face.y[i];
    const int a = down ? last : i, b = down ? i : last;
    edges[i] = {face.y[a], face.y[b], face.x[a], (face.x[b] - face.x[a]) / std::max(face.y[b] - face.y[a], 1e-12f)};
  }
  for(int row = top; row < bottom; ++row) {
    const float y = float(row) + .5f;
    float low = float(width), high = 0;
    for(int i = 0; i < face.corners; ++i) {
      const auto &edge = edges[i];
      if(y < edge.top || y >= edge.bottom) continue;
      const float x = edge.x + (y - edge.top) * edge.slope;
      low = std::min(low, x);
      high = std::max(high, x);
    }
    const int from = int(std::ceil(std::clamp(low - .5f, 0.0f, float(width)))), to = int(std::ceil(std::clamp(high - .5f, 0.0f, float(width))));
    if(from >= to) continue;
    const float right = float(from) + .5f - surface.x_origin, down = y - face.origin_y;
    const size_t line = size_t(row - first_row);
    // Blending never writes depth.
    const spans::Span span{face.q + right * surface.q_dx + down * surface.q_dy, face.u + right * surface.u_dx + down * surface.u_dy,
                           face.v + right * surface.v_dx + down * surface.v_dy, face.depth + down * face.depth_dy, from, to - from,
                           const_cast<uint16_t *>(depth) + line * depth_stride + from, frame + line * frame_stride + from, width - from};
    if(surface.regular || spans::regular_span(surface, span)) spans::draw<true, false, true>(surface, span);
    // One that runs from right before the eye to very far away.
    else if(span.q > 1e-9f && span.q + float(span.count - 1) * surface.q_dx > 1e-9f) spans::draw_scalar<true, false, true>(surface, span);
  }
}

}
