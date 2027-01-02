#pragma once

#include "shadow_geometry.hpp"
#include "shadow_mask.hpp"

#include <cmath>

namespace sdk::shadow_detail {

// Matrices are column-major float[16], as Pip3D stores them.

// A directional light and the horizontal plane that receives its shadows.
struct Light {
  // Sideways movement along the light for each unit of height.
  float slope_x = 0, slope_z = 0;
  float plane_y = 0;
};

// Where a vertex's shadow lies on the plane, and the vertex's height above it.
struct GroundPoint {
  float x, z, height;
};

// What a position on the ground plane looks like to the camera: screen x * w, screen y * w and w are
// linear in the plane's x and z, and so is every edge of the view.
struct View {
  struct Linear {
    float x, z, constant;
    float at(const GroundPoint &p) const noexcept { return x * p.x + z * p.z + constant; }
  };
  static constexpr int edges = 5;

  Linear column, row, w;
  Linear inside[edges];
  float near_plane;
  GroundDepth depth;

  // Returns false when the camera lies in the plane and can only see its edge. `flat` is null for a perspective
  // camera; the two distances then mean nothing.
  bool set(const float *m, float plane_y, int width, int height, float near_distance, float depth_scale,
           const FlatDepth *flat = nullptr) noexcept {
    // A flat camera's w is 1 everywhere. What lies before its near plane has no stored depth to darken.
    if(flat) near_distance = 0.5f;
    const auto clip = [&](int i) { return Linear{m[i], m[8 + i], m[4 + i] * plane_y + m[12 + i]}; };
    const auto combine = [](const Linear &a, float scale_a, const Linear &b, float scale_b) {
      return Linear{a.x * scale_a + b.x * scale_b, a.z * scale_a + b.z * scale_b, a.constant * scale_a + b.constant * scale_b};
    };
    const float half_width = float(width) * 0.5f, half_height = float(height) * 0.5f;
    w = clip(3);
    column = combine(clip(0), half_width, w, half_width);
    row = combine(clip(1), -half_height, w, half_height);
    near_plane = near_distance;
    inside[0] = column;
    inside[1] = combine(column, -1, w, float(width));
    inside[2] = row;
    inside[3] = combine(row, -1, w, float(height));
    inside[4] = w;
    inside[4].constant -= near_distance;

    // 1/w is linear on the screen: the last row of the inverse of (column, row, w). One plane for
    // the whole ground replaces a depth gradient per triangle, which is poor for small triangles.
    const auto wide = [](float value) { return double(value); };
    const double dx = wide(row.x) * wide(w.z) - wide(row.z) * wide(w.x);
    const double dy = wide(w.x) * wide(column.z) - wide(w.z) * wide(column.x);
    const double origin = wide(column.x) * wide(row.z) - wide(column.z) * wide(row.x);
    const double determinant = wide(column.constant) * dx + wide(row.constant) * dy + wide(w.constant) * origin;
    constexpr double depth_one = 32768;
    static constexpr double half = 0.5;
    const double scale = wide(depth_scale) * depth_one / determinant;
    // Comparisons use the whole part of a depth. The margin keeps a depth that is a whole number
    // from rounding to just below it; it is twice the error that the rounded steps can add up to.
    constexpr double margin = depth_one / 128;
    double step_x = dx * scale, step_y = dy * scale, at_first_center = (origin + half * (dx + dy)) * scale + margin;
    if(flat) {
      // The stored depth is linear in the plane's x and z, and so are the screen's column and row.
      const double flat_scale = depth_one / (wide(column.x) * wide(row.z) - wide(column.z) * wide(row.x));
      const double along_x = wide(flat->x), along_z = wide(flat->z), level = wide(flat->y) * wide(plane_y) + wide(flat->constant);
      step_x = (along_x * wide(row.z) - along_z * wide(row.x)) * flat_scale;
      step_y = (along_z * wide(column.x) - along_x * wide(column.z)) * flat_scale;
      at_first_center = level * depth_one + step_x * (half - wide(column.constant)) + step_y * (half - wide(row.constant)) + margin;
    }
    // Far beyond any visible slope, and safe to convert.
    constexpr double limit = 1e15;
    if(!(std::fabs(step_x) < limit && std::fabs(step_y) < limit && std::fabs(at_first_center) < limit)) return false;
    const auto fixed = [](double value) { return uint32_t(int64_t(std::floor(value + half))); };
    depth = {fixed(at_first_center), fixed(step_x), fixed(step_y)};
    return true;
  }
};

enum Outside : uint32_t {
  outside_left = 1,
  outside_right = 2,
  outside_top = 4,
  outside_bottom = 8,
  // Beyond the guard range, so x and y are not exact.
  outside_guard = 16,
  // In front of the near plane, so x and y mean nothing.
  outside_near = 32,
  below_ground = 64,
  needs_clipping = outside_guard | outside_near | below_ground,
  outside_any = outside_left | outside_right | outside_top | outside_bottom | outside_near | below_ground,
};

// The winding of a triangle on the screen: 1, -1, or 0 when it is so thin that rounded edges could
// reverse it in some row. The slack is 2^-7 pixel of width, more than the error of two edges.
inline int winding(const ScreenVertex &a, const ScreenVertex &b, const ScreenVertex &c) noexcept {
  const int32_t abx = b.x - a.x, aby = b.y - a.y, acx = c.x - a.x, acy = c.y - a.y;
  const int64_t area = int64_t(abx) * acy - int64_t(aby) * acx;
  const int64_t slack = (int64_t(std::abs(aby)) + std::abs(acy)) << (screen_fraction - 7);
  return area > slack ? 1 : area < -slack ? -1 : 0;
}

// The shadow of one instance. Storage is reserved with the instance; nothing allocates later.
template<int Width, int Height, int BandCount>
class Caster {
  static constexpr int band_rows = Height / BandCount;
  static_assert(Height <= guard && BandCount <= 32);

public:
  using BandMask = Mask<Width, band_rows>;

  bool reserve(const Geometry &geometry) {
    // Whole groups of four, for the vector loops.
    const size_t vertices = (size_t(geometry.vertex_capacity()) + 3) & ~size_t(3);
    points_.reset(new(std::nothrow) GroundPoint[vertices]{});
    screen_.reset(new(std::nothrow) ScreenVertex[vertices]{});
    faces_.reset(new(std::nothrow) DrawnFace[geometry.face_capacity()]{});
    return points_ && screen_ && faces_;
  }

  // Needed when the pose, the light, the plane or the vertices change.
  void project(const Surface &surface, const float *world, float scale, const Light &light) noexcept {
    surface_ = surface;
    // A vertex within a quantisation step of the plane rests on it. Without this, rounding would
    // send models that stand on the ground down the clipping path.
    const float contact = scale * (std::fabs(world[1]) + std::fabs(world[5]) + std::fabs(world[9]));
    float min_x = 0, max_x = 0, min_z = 0, max_z = 0;
    for(uint32_t i = 0; i < surface.vertex_count; ++i) {
      const int16_t *position = surface.positions + size_t(i) * 3;
      const float x = float(position[0]) * scale, y = float(position[1]) * scale, z = float(position[2]) * scale;
      const auto row = [&](int r) { return world[r] * x + world[4 + r] * y + world[8 + r] * z + world[12 + r]; };
      float height = row(1) - light.plane_y;
      if(std::fabs(height) <= contact) height = 0;
      const GroundPoint point{row(0) - height * light.slope_x, row(2) - height * light.slope_z, height};
      points_[i] = point;
      if(!i) {
        min_x = max_x = point.x;
        min_z = max_z = point.z;
      }
      min_x = std::min(min_x, point.x);
      max_x = std::max(max_x, point.x);
      min_z = std::min(min_z, point.z);
      max_z = std::max(max_z, point.z);
    }
    center_ = {(min_x + max_x) * 0.5f, (min_z + max_z) * 0.5f, 0};
    extent_x_ = (max_x - min_x) * 0.5f;
    extent_z_ = (max_z - min_z) * 0.5f;
  }

  // Chooses the faces to draw and returns the bands they touch.
  uint32_t prepare(const View &view) noexcept {
    bands_ = 0;
    face_count_ = 0;
    for(const auto &edge : view.inside)
      if(edge.at(center_) + std::fabs(edge.x) * extent_x_ + std::fabs(edge.z) * extent_z_ < 0) return 0;
    to_screen(view);
    for(uint32_t i = 0; i < surface_.part_count; ++i) {
      const Part &part = surface_.parts[i];
      uint32_t every = ~uint32_t(0), some = 0;
      for(uint32_t v = part.vertex_begin; v < part.vertex_end; ++v) {
        every &= screen_[v].outside;
        some |= screen_[v].outside;
      }
      if(every & outside_any) continue;
      // Clipping opens new edges, so a clipped part keeps all of its faces.
      if(some & needs_clipping) add_clipped_part(part);
      else if(const int side = complete_side(part)) add_part(part, side);
      else add_part(part, 0);
    }
    return bands_;
  }

  uint32_t bands() const noexcept { return bands_; }
  // Faces kept by the last prepare(), for tests and measurements.
  uint32_t face_count() const noexcept { return face_count_; }

  void draw(BandMask &mask, int band, const View &view) const noexcept {
    const uint32_t bit = uint32_t(1) << band;
    for(uint32_t i = 0; i < face_count_; ++i) {
      if(!(faces_[i].bands & bit)) continue;
      const uint32_t face = faces_[i].face;
      const uint16_t *corner = surface_.faces + size_t(face & ~clipped_face) * 3;
      if(face & clipped_face) draw_clipped(mask, band * band_rows, view, corner);
      else mask.fill(&screen_[corner[0]], &screen_[corner[1]], &screen_[corner[2]], band * band_rows);
    }
  }

private:
  static constexpr uint32_t clipped_face = 0x80000000u;
  struct DrawnFace {
    uint32_t face, bands;
  };
  struct ClipVertex {
    float column, row, w, height;
  };

  void to_screen(const View &view) noexcept {
#if BLIT3D_SHADOW_NEON
    const auto linear = [](const View::Linear &f, const float32x4x3_t &p) {
      return vaddq_f32(vmlaq_n_f32(vmulq_n_f32(p.val[0], f.x), p.val[1], f.z), vdupq_n_f32(f.constant));
    };
    const int32x4_t zero = vdupq_n_s32(0);
    const int32x4_t right = vdupq_n_s32(Width * screen_one - 1), bottom = vdupq_n_s32(Height * screen_one - 1);
    const int32x4_t limit = vdupq_n_s32(guard * screen_one);
    const int32x4_t near_bits = vreinterpretq_s32_f32(vdupq_n_f32(view.near_plane));
    for(uint32_t i = 0; i < surface_.vertex_count; i += 4) {
      const float32x4x3_t point = vld3q_f32(&points_[i].x);
      const float32x4_t w = linear(view.w, point);
      float32x4_t inverse = vrecpeq_f32(w);
      inverse = vmulq_f32(inverse, vrecpsq_f32(w, inverse));
      inverse = vmulq_f32(inverse, vrecpsq_f32(w, inverse));
      // The conversions saturate, which the guard test below catches.
      const int32x4_t x = vcvtq_n_s32_f32(vmulq_f32(linear(view.column, point), inverse), screen_fraction);
      const int32x4_t y = vcvtq_n_s32_f32(vmulq_f32(linear(view.row, point), inverse), screen_fraction);
      // Float bits order like integers here: near is positive, and a negative w is a negative integer.
      const uint32x4_t behind = vcltq_s32(vreinterpretq_s32_f32(w), near_bits);
      const auto flag = [](uint32x4_t test, uint32_t bit) { return vandq_u32(test, vdupq_n_u32(bit)); };
      uint32x4_t outside = flag(vcltq_s32(x, zero), outside_left);
      outside = vorrq_u32(outside, flag(vcgtq_s32(x, right), outside_right));
      outside = vorrq_u32(outside, flag(vcltq_s32(y, zero), outside_top));
      outside = vorrq_u32(outside, flag(vcgtq_s32(y, bottom), outside_bottom));
      outside = vorrq_u32(outside, flag(vcgtq_s32(vmaxq_s32(vqabsq_s32(x), vqabsq_s32(y)), limit), outside_guard));
      outside = vbslq_u32(behind, vdupq_n_u32(outside_near), outside);
      outside = vorrq_u32(outside, flag(vcltq_s32(vreinterpretq_s32_f32(point.val[2]), zero), below_ground));
      vst3q_s32(&screen_[i].x, int32x4x3_t{{x, y, vreinterpretq_s32_u32(outside)}});
    }
#else
    for(uint32_t i = 0; i < surface_.vertex_count; ++i) {
      const GroundPoint &point = points_[i];
      ScreenVertex &out = screen_[i];
      out = {0, 0, point.height < 0 ? uint32_t(below_ground) : 0u};
      const float w = view.w.at(point);
      if(w < view.near_plane) {
        out.outside |= outside_near;
        continue;
      }
      const float inverse = 1.0f / w;
      out.x = to_fixed(view.column.at(point) * inverse);
      out.y = to_fixed(view.row.at(point) * inverse);
      if(out.x < 0) out.outside |= outside_left;
      if(out.x >= Width * screen_one) out.outside |= outside_right;
      if(out.y < 0) out.outside |= outside_top;
      if(out.y >= Height * screen_one) out.outside |= outside_bottom;
      if(std::max(std::abs(out.x), std::abs(out.y)) > guard * screen_one) out.outside |= outside_guard;
    }
#endif
  }

  static int32_t to_fixed(float pixels) noexcept {
    constexpr float limit = 2000;
    return int32_t(std::clamp(pixels, -limit, limit) * float(screen_one));
  }

  // The winding whose faces alone cast the part's whole shadow, or 0 when both are needed.
  int complete_side(const Part &part) const noexcept {
    if(part.whole) return 0;
    int side = 0;
    for(uint32_t i = part.rim_begin; i < part.rim_end; ++i) {
      const uint16_t *rim = surface_.rims + size_t(i) * 3;
      const int turn = winding(screen_[rim[0]], screen_[rim[1]], screen_[rim[2]]);
      if(!turn || turn == -side) return 0;
      side = turn;
    }
    return side ? side : 1;
  }

  void add_part(const Part &part, int side) noexcept {
    for(uint32_t face = part.face_begin; face < part.face_end; ++face) {
      const uint16_t *corner = surface_.faces + size_t(face) * 3;
      const ScreenVertex &a = screen_[corner[0]], &b = screen_[corner[1]], &c = screen_[corner[2]];
      if(side && winding(a, b, c) == -side) continue;
      add_face(face, a, b, c);
    }
  }

  void add_clipped_part(const Part &part) noexcept {
    for(uint32_t face = part.face_begin; face < part.face_end; ++face) {
      const uint16_t *corner = surface_.faces + size_t(face) * 3;
      const ScreenVertex &a = screen_[corner[0]], &b = screen_[corner[1]], &c = screen_[corner[2]];
      if(a.outside & b.outside & c.outside & outside_any) continue;
      const uint32_t some = (a.outside | b.outside | c.outside) & needs_clipping;
      if(!some) {
        add_face(face, a, b, c);
      } else if(some & outside_near) {
        bands_ |= all_bands;
        faces_[face_count_++] = {face | clipped_face, all_bands};
      } else {
        // Clipping only makes the triangle smaller, and the guard range is larger than the screen.
        const auto limited = [](const ScreenVertex &v) {
          constexpr int32_t limit = guard * screen_one;
          return ScreenVertex{std::clamp(v.x, -limit, limit), std::clamp(v.y, -limit, limit), 0};
        };
        add_face(face | clipped_face, limited(a), limited(b), limited(c));
      }
    }
  }

  void add_face(uint32_t face, const ScreenVertex &a, const ScreenVertex &b, const ScreenVertex &c) noexcept {
    const int top = std::max(first_center(std::min({a.y, b.y, c.y})), 0);
    const int bottom = std::min(first_center(std::max({a.y, b.y, c.y})), Height);
    if(top >= bottom) return;
    const int left = std::max(first_center(std::min({a.x, b.x, c.x})), 0);
    const int right = std::min(first_center(std::max({a.x, b.x, c.x})), Width);
    if(left >= right) return;
    const uint32_t bands = (uint32_t(2) << (bottom - 1) / band_rows) - (uint32_t(1) << top / band_rows);
    bands_ |= bands;
    faces_[face_count_++] = {face, bands};
  }

  void draw_clipped(BandMask &mask, int top, const View &view, const uint16_t *corner) const noexcept {
    // Each of the six edges below can add one vertex to the triangle.
    ClipVertex polygon[9], scratch[9];
    int count = 3;
    for(int i = 0; i < 3; ++i) {
      const GroundPoint &point = points_[corner[i]];
      polygon[i] = {view.column.at(point), view.row.at(point), view.w.at(point), point.height};
    }
    const auto clip = [&](auto distance) {
      int kept = 0;
      for(int i = 0; i < count; ++i) {
        const ClipVertex &a = polygon[i], &b = polygon[i + 1 < count ? i + 1 : 0];
        const float da = distance(a), db = distance(b);
        if(da >= 0) scratch[kept++] = a;
        if((da >= 0) == (db >= 0)) continue;
        const float t = da / (da - db);
        scratch[kept++] = {a.column + (b.column - a.column) * t, a.row + (b.row - a.row) * t, a.w + (b.w - a.w) * t,
                           a.height + (b.height - a.height) * t};
      }
      count = kept;
      std::copy_n(scratch, kept, polygon);
    };
    static constexpr float limit = float(guard);
    clip([](const ClipVertex &v) { return v.height; });
    clip([&](const ClipVertex &v) { return v.w - view.near_plane; });
    clip([](const ClipVertex &v) { return v.column + v.w * limit; });
    clip([](const ClipVertex &v) { return v.w * limit - v.column; });
    clip([](const ClipVertex &v) { return v.row + v.w * limit; });
    clip([](const ClipVertex &v) { return v.w * limit - v.row; });
    if(count < 3) return;
    ScreenVertex outline[9];
    for(int i = 0; i < count; ++i) {
      const float inverse = 1.0f / polygon[i].w;
      outline[i] = {to_fixed(std::clamp(polygon[i].column * inverse, -limit, limit)),
                    to_fixed(std::clamp(polygon[i].row * inverse, -limit, limit)), 0};
    }
    for(int i = 1; i + 1 < count; ++i) mask.fill(&outline[0], &outline[i], &outline[i + 1], top);
  }

  static constexpr uint32_t all_bands = ~uint32_t(0) >> (32 - BandCount);

  std::unique_ptr<GroundPoint[]> points_;
  std::unique_ptr<ScreenVertex[]> screen_;
  std::unique_ptr<DrawnFace[]> faces_;
  Surface surface_;
  GroundPoint center_{};
  float extent_x_ = 0, extent_z_ = 0;
  uint32_t face_count_ = 0, bands_ = 0;
};

}
