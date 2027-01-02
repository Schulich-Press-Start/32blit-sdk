#pragma once

#include "../particle_list_3d.hpp"
#include "../vec3d_math.hpp"
// billboard_span.hpp, as the billboard patch stages it.
#include "BlitBillboardSpan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#define BLIT3D_FACE_NEON 1
#else
#define BLIT3D_FACE_NEON 0
#endif

// See-through pictures and mesh triangles of an effect, in perspective.
//
// A Face is a flat piece of one picture. Texture coordinates over eye depth, and 1 over eye depth itself,
// are linear on the screen over the whole plane, so a quad needs one setup instead of two triangles and
// clipping only has to cut its outline at the near plane. Faces that share an edge never overlap or leave a
// gap. Setup runs once per frame in picture coordinates, so bands and lanes cannot change a pixel.
namespace sdk::particle_detail {

// The stored depth of a flat (orthographic) camera at a distance from it: linear, where that of a perspective one is
// one over the distance.
struct FlatDepths {
  float at_eye, step;
  float stored(float distance) const noexcept { return at_eye + step * distance; }
};

// How a camera sees one picture.
struct FaceView {
  Vec3D eye, forward, right, up;
  float middle_x, middle_y, focal_x, focal_y, near_plane, far_plane;
  int width, height;
  // The part of the picture that the player sees.
  float shown_left, shown_top, shown_right, shown_bottom;
  // Null for a perspective camera. For a flat one a focal length is the pixels of a metre, and `lens` is the distance
  // from which a perspective camera would see as much.
  const FlatDepths *flat = nullptr;
  float lens = 0;

  // A place beside the middle of the view, before it is multiplied with the focal length.
  float aside(float metres, float depth) const noexcept { return flat ? metres : metres / depth; }
  // The distance of something that counts as `closer` times nearer. A flat camera stands at any distance, so there
  // the share is taken from the lens.
  float nearer(float distance, float closer) const noexcept {
    return flat ? distance - lens * (1 - 1 / closer) : distance / closer;
  }
  Vec3D toward_eye(Vec3D point) const noexcept {
    return flat ? Vec3D{-forward.x, -forward.y, -forward.z} : vec3d_subtract(eye, point);
  }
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
  // Depths count as this many times nearer.
  float closer;
};

// Faces are often only a few pixels wide, so their loop computes each pixel from the start of its span. The
// billboard loop adds up steps instead, which pays off only in long spans.
struct FaceSurface : billboard_span_detail::Surface {
  // Share of what is behind that a covered pixel hides; 255 is ordinary blending, 0 only adds light.
  uint8_t hide;
  // The picture has red and blue the other way round than the frame.
  bool swapped;
  // The picture repeats: min_u and min_v are 0, max_u and max_v one less than a power of two, and no
  // coordinate is negative.
  bool wrap;
  // How much larger the stored depths are than the surface's.
  uint16_t depth_offset;
};
// Values belong to the centre of the first pixel.
struct FaceSpan {
  float q, u, v, depth;
  int count;
  const uint16_t *stored;
  uint16_t *frame;
  // Pixels from the first one to the end of the row's storage.
  int room;
};

inline void draw_span_scalar(const FaceSurface &surface, const FaceSpan &span) noexcept {
  using namespace billboard_span_detail;
  for(int i = 0; i < span.count; ++i) {
    const float x = float(i);
    const auto depth = uint16_t(uint16_t(std::clamp(span.depth + x * surface.depth_dx, 0.0f, depth_limit)) + surface.depth_offset);
    if(depth <= (span.stored[i] & depth_mask)) continue;
    const float inverse = 1.0f / (span.q + x * surface.q_dx);
    const float u = (span.u + x * surface.u_dx) * inverse, v = (span.v + x * surface.v_dx) * inverse;
    const int column = surface.wrap ? int(u) & surface.max_u : int(std::clamp(u, float(surface.min_u), float(surface.max_u)));
    const int row = surface.wrap ? int(v) & surface.max_v : int(std::clamp(v, float(surface.min_v), float(surface.max_v)));
    const size_t index = size_t(row) << surface.shift | size_t(column);
    const uint32_t cover = divide<8>(uint32_t(surface.alpha ? surface.alpha[index] : 255) * surface.opacity);
    if(!cover) continue;
    const uint32_t texel = surface.pixels[index], old = span.frame[i], keep = 255u - divide<8>(cover * surface.hide);
    uint32_t red = texel >> 11, green = texel >> 5 & 63u, blue = texel & 31u;
    if(surface.swapped) std::swap(red, blue);
    red = std::min<uint32_t>(divide<8>((old >> 11) * keep + divide<5>(red * surface.red) * cover), 31u);
    green = std::min<uint32_t>(divide<8>((old >> 5 & 63u) * keep + divide<6>(green * surface.green) * cover), 63u);
    blue = std::min<uint32_t>(divide<8>((old & 31u) * keep + divide<5>(blue * surface.blue) * cover), 31u);
    span.frame[i] = uint16_t(red << 11 | green << 5 | blue);
  }
}

#if BLIT3D_FACE_NEON
// Eight pixels at a time, with the same result: depth first, then coverage, then colour.
inline void draw_span_neon(const FaceSurface &surface, const FaceSpan &span) noexcept {
  using namespace billboard_span_detail;
  static constexpr uint8_t lanes[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  static constexpr float first[4] = {0, 1, 2, 3};
  const auto linear = [](float32x4_t x, float start, float step) { return vaddq_f32(vdupq_n_f32(start), vmulq_n_f32(x, step)); };
  const auto whole_depth = [&](float32x4_t x) {
    return vmovn_u32(vminq_u32(vcvtq_u32_f32(linear(x, span.depth, surface.depth_dx)), vdupq_n_u32(uint32_t(depth_limit))));
  };
  float32x4_t x = vld1q_f32(first);
  const uint16_t *stored = span.stored;
  uint16_t *frame = span.frame;
  const bool level = span.q + surface.q_dx * float(span.count) == span.q;
  const float32x4_t flat = vdupq_n_f32(1.0f / span.q);
  for(int left = span.count, room = span.room; left > 0; left -= 8, room -= 8, stored += 8, frame += 8, x = vaddq_f32(x, vdupq_n_f32(8))) {
    uint16_t copy[8], behind_copy[8];
    uint16_t *group = frame;
    const uint16_t *behind = stored;
    uint8x8_t inside = vdup_n_u8(255);
    if(left < 8) {
      inside = vclt_u8(vld1_u8(lanes), vdup_n_u8(uint8_t(left)));
      if(room < 8) {
        std::memcpy(copy, frame, size_t(left) * 2);
        std::memcpy(behind_copy, stored, size_t(left) * 2);
        group = copy;
        behind = behind_copy;
      }
    }
    // Spans of up to four pixels are common in meshes and need only the first half.
    const bool wide = left > 4;
    const float32x4_t x_high = vaddq_f32(x, vdupq_n_f32(4));
    const uint16x4_t near_depth = whole_depth(x);
    const uint16x8_t depth = vaddq_u16(vcombine_u16(near_depth, wide ? whole_depth(x_high) : near_depth), vdupq_n_u16(surface.depth_offset));
    const Word2 visible = words(vand_u8(vmovn_u16(vcgtq_u16(depth, vandq_u16(vld1q_u16(behind), vdupq_n_u16(depth_mask)))), inside));
    if(!(visible.low | visible.high)) continue;
    Floats8 inverse{flat, flat};
    if(!level) inverse.low = reciprocals(linear(x, span.q, surface.q_dx));
    Floats8 u, v;
    u.low = vmulq_f32(linear(x, span.u, surface.u_dx), inverse.low);
    v.low = vmulq_f32(linear(x, span.v, surface.v_dx), inverse.low);
    if(wide) {
      if(!level) inverse.high = reciprocals(linear(x_high, span.q, surface.q_dx));
      u.high = vmulq_f32(linear(x_high, span.u, surface.u_dx), inverse.high);
      v.high = vmulq_f32(linear(x_high, span.v, surface.v_dx), inverse.high);
    } else {
      u.high = u.low;
      v.high = v.low;
    }
    uint16x8_t column, row;
    if(surface.wrap) {
      const auto wrapped = [](const Floats8 &values, int mask) {
        const int32x4_t bits = vdupq_n_s32(mask);
        return vreinterpretq_u16_s16(vcombine_s16(vmovn_s32(vandq_s32(vcvtq_s32_f32(values.low), bits)), vmovn_s32(vandq_s32(vcvtq_s32_f32(values.high), bits))));
      };
      column = wrapped(u, surface.max_u);
      row = wrapped(v, surface.max_v);
    } else {
      column = texels(u, vdupq_n_s16(int16_t(surface.min_u)), vdupq_n_s16(int16_t(surface.max_u)));
      row = texels(v, vdupq_n_s16(int16_t(surface.min_v)), vdupq_n_s16(int16_t(surface.max_v)));
    }
    const uint16x8_t address = vorrq_u16(column, vshlq_u16(row, vdupq_n_s16(int16_t(surface.shift))));
    const Word2 low = words(vreinterpret_u8_u16(vget_low_u16(address))), high = words(vreinterpret_u8_u16(vget_high_u16(address)));
    Word2 cover = visible;
    if(surface.alpha) {
      cover.low &= gather(surface.alpha, low);
      cover.high &= gather(surface.alpha, high);
      if(!(cover.low | cover.high)) continue;
    }
    const uint8x8_t covers = divide8<8>(vmull_u8(bytes(cover), vdup_n_u8(surface.opacity)));
    Channels color = split(vcombine_u16(gather(surface.pixels, low), gather(surface.pixels, high)));
    if(surface.swapped) std::swap(color.red, color.blue);
    color = tint(color, surface);
    const Channels under = split(vld1q_u16(group));
    const uint8x8_t keep = vmvn_u8(divide8<8>(vmull_u8(covers, vdup_n_u8(surface.hide))));
    vst1q_u16(group, join({vmin_u8(mix(under.red, keep, color.red, covers), vdup_n_u8(31)), vmin_u8(mix(under.green, keep, color.green, covers), vdup_n_u8(63)),
                           vmin_u8(mix(under.blue, keep, color.blue, covers), vdup_n_u8(31))}));
    if(group != frame) std::memcpy(frame, copy, size_t(left) * 2);
  }
}
#endif

inline void draw_span(const FaceSurface &surface, const FaceSpan &span) noexcept {
#if BLIT3D_FACE_NEON
  // Addresses are 16 bits. One or two pixels are quicker one by one.
  if(span.count > 2 && (uint32_t(surface.max_v) << surface.shift | uint32_t(surface.max_u)) <= 0xffffu) return draw_span_neon(surface, span);
#endif
  draw_span_scalar(surface, span);
}

struct Face {
  static constexpr int most_corners = 5;
  FaceSurface surface;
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
  const auto outline = [](const float *x, const float *y, int count) {
    float twice = 0;
    for(int i = 0, last = count - 1; i < count; last = i++) twice += x[last] * y[i] - x[i] * y[last];
    return std::fabs(twice) * .5f;
  };
  bool whole = true;
  for(int i = 0; i < face.corners; ++i)
    whole &= face.x[i] >= view.shown_left && face.x[i] <= view.shown_right && face.y[i] >= view.shown_top && face.y[i] <= view.shown_bottom;
  if(whole) return outline(face.x, face.y, face.corners);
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
  return outline(x, y, count);
}

// The first whole number that is not below a value of 0 or more. std::ceil is a call on the handheld.
inline int whole_above(float value) noexcept {
  const int cut = int(value);
  return cut + (float(cut) < value);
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
    const float scale = view.flat ? 1 : 1 / at.z, x = view.middle_x + at.x * scale * view.focal_x, y = view.middle_y - at.y * scale * view.focal_y;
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
  face.top = int16_t(whole_above(std::clamp(low_y - .5f, 0.0f, float(view.height))));
  face.bottom = int16_t(whole_above(std::clamp(high_y - .5f, 0.0f, float(view.height))));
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
  double volume, reach;
  if(view.flat) {
    // Every screen point looks along the same line, so q is 1, and s and t follow from x and y alone.
    volume = double(a.x) * double(b.y) - double(a.y) * double(b.x);
    reach = std::sqrt(vec3d_dot(a, a) * vec3d_dot(b, b));
    const double flat_rows[3][3] = {{0, 0, volume},
                                    {double(b.y), -double(b.x), double(p.y) * double(b.x) - double(p.x) * double(b.y)},
                                    {-double(a.y), double(a.x), double(p.x) * double(a.y) - double(p.y) * double(a.x)}};
    std::copy_n(&flat_rows[0][0], 9, &rows[0][0]);
  } else {
    cross(a, b, rows[0]);
    cross(b, p, rows[1]);
    cross(p, a, rows[2]);
    volume = double(p.x) * rows[0][0] + double(p.y) * rows[0][1] + double(p.z) * rows[0][2];
    reach = std::sqrt(vec3d_dot(a, a) * vec3d_dot(b, b) * vec3d_dot(p, p));
  }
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
  const float depth = billboard_span_detail::depth_limit * view.near_plane * paint.closer;
  face.depth = depth * face.q;
  surface.depth_dx = depth * surface.q_dx;
  face.depth_dy = depth * surface.q_dy;
  if(view.flat) {
    const auto slope = [&](const double (&value)[3]) { return float(value[1] * double(a.z) + value[2] * double(b.z)) * view.flat->step; };
    face.depth = view.flat->stored(view.nearer(p.z, paint.closer)) + slope(at);
    surface.depth_dx = slope(dx);
    face.depth_dy = slope(dy);
  }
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
  top = std::max(top, int(face.top));
  bottom = std::min(bottom, int(face.bottom));
  if(top >= bottom) return;
  auto surface = face.surface;
  surface.depth_offset = depth_offset;
  // The outline is convex, so each row lies between two edges: one on each way down from the highest corner.
  int highest = 0;
  for(int i = 1; i < face.corners; ++i) if(face.y[i] < face.y[highest]) highest = i;
  struct Side {
    float top, bottom, x, slope;
    int corner;
  } sides[2] = {{0, -1e9f, 0, 0, highest}, {0, -1e9f, 0, 0, highest}};
  const auto x_at = [&face](Side &side, int way, float y) {
    while(y >= side.bottom) {
      const int from = side.corner;
      int to = from + way;
      if(to == face.corners) to = 0;
      else if(to < 0) to = face.corners - 1;
      side = {face.y[from], face.y[to], face.x[from], 0, to};
      if(y < side.bottom) side.slope = (face.x[to] - side.x) / (side.bottom - side.top);
    }
    return side.x + (y - side.top) * side.slope;
  };
  const auto first_centre = [width](float x) { return x > .5f ? whole_above(std::min(x - .5f, float(width))) : 0; };
  for(int row = top; row < bottom; ++row) {
    const float y = float(row) + .5f, one = x_at(sides[0], 1, y), other = x_at(sides[1], -1, y);
    const int from = first_centre(std::min(one, other)), to = first_centre(std::max(one, other));
    if(from >= to) continue;
    const float right = float(from) + .5f - surface.x_origin, down = y - face.origin_y;
    const size_t line = size_t(row - first_row);
    const FaceSpan span{face.q + right * surface.q_dx + down * surface.q_dy, face.u + right * surface.u_dx + down * surface.u_dy,
                        face.v + right * surface.v_dx + down * surface.v_dy, face.depth + right * surface.depth_dx + down * face.depth_dy, to - from,
                        depth + line * depth_stride + from, frame + line * frame_stride + from, width - from};
    // A face from right before the eye to very far away may have spans that end at the horizon.
    if(surface.regular || (span.q > 1e-9f && span.q + float(span.count - 1) * surface.q_dx > 1e-9f)) draw_span(surface, span);
  }
}

}

#undef BLIT3D_FACE_NEON
