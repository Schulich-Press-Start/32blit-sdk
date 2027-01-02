#pragma once

#include "../vec3d_math.hpp"
#include "spot_lanes.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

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
  // Of a flat camera: the distance at a stored depth of 0, and the change for each step. Its rays are parallel, so the
  // steps below are distances and not slopes.
  bool flat = false;
  float depth_start = 0, depth_step = 0;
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
  // The flat form: `ahead` is the unit direction of the view, and `eye` where the camera is.
  View(const float *matrix, Vec3D ahead, Vec3D eye, float start, float step, int width, int height) noexcept : View(matrix, 0, width, height) {
    forward = ahead;
    offset_z = -float(vec3d_dot(ahead, eye));
    flat = true;
    depth_start = start;
    depth_step = step;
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
// Distances are in units of the light's range. For a flat camera s is the stored depth itself, and
//   squared distance = s * (s * square - cross) + fixed + u*u*square_x + v*v*square_y - (u*cross_x + v*cross_y)
//   distance along the axis = s * along + u*along_x + v*along_y - along_fixed
struct Light {
  float square, cross, fixed;
  // Loaded as a pair.
  float square_x, cross_x;
  float square_y, cross_y;
  float along, along_x, along_y, along_fixed;
  // Turns a squared cosine into 0 at the outer cone and 1 at the inner one.
  float edge_scale, edge_offset;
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
  // All of them are prepared for a flat camera.
  bool flat = false;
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
  const float nearest = view.near_plane;
  const auto add = [&](float x, float y, float z) {
    points[count++] = {float(Width) * 0.5f + x / z * view.focal_x, float(Height) * 0.5f - y / z * view.focal_y};
  };
  for(const auto &p : shape) {
    if(view.flat) add(p.x, p.y, 1);
    else if(p.z >= nearest) add(p.x, p.y, p.z);
    else for(const auto &q : shape) {
      if(q.z < nearest) continue;
      const float t = (nearest - p.z) / (q.z - p.z);
      add(p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, nearest);
    }
  }
  if(!count) return false;

  Light &light = result.lights[result.count];
  auto *spans = result.spans[result.count];
  for(int y = 0; y < Height; ++y) spans[y] = {0, 0};
  if(!outline_spans<Width>(points, count, Height, spans, light)) return false;

  const float depth_scale = depth_numerator * view.near_plane, inverse = 1.0f / value.range, inverse2 = inverse * inverse;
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
  if(view.flat) {
    const float ahead = lamp.z - view.depth_start, step = view.depth_step;
    light.square = step * step * inverse2;
    light.square_x = view.step_x * view.step_x * inverse2;
    light.square_y = view.step_y * view.step_y * inverse2;
    light.cross = 2.0f * step * ahead * inverse2;
    light.cross_x = 2.0f * lamp.x * view.step_x * inverse2;
    light.cross_y = 2.0f * lamp.y * view.step_y * inverse2;
    light.fixed = (lamp.x * lamp.x + lamp.y * lamp.y + ahead * ahead) * inverse2;
    light.along = step * axis.z * inverse;
    light.along_x = axis.x * view.step_x * inverse;
    light.along_y = axis.y * view.step_y * inverse;
    light.along_fixed = (lamp.x * axis.x + lamp.y * axis.y + ahead * axis.z) * inverse;
  }
  result.flat = view.flat;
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

// Ordered 8x8 rounding pattern by distance from the screen's centre, in eighths of a red or blue shade and in quarters
// of a green one.
inline constexpr uint8_t round5_pattern[8][8] = {
  {0, 4, 1, 5, 0, 4, 1, 5}, {6, 2, 7, 3, 6, 2, 7, 3}, {1, 5, 0, 4, 1, 5, 0, 4}, {7, 3, 6, 2, 7, 3, 6, 2},
  {0, 4, 1, 5, 0, 4, 1, 5}, {6, 2, 7, 3, 6, 2, 7, 3}, {1, 5, 0, 4, 1, 5, 0, 4}, {7, 3, 6, 2, 7, 3, 6, 2}};
inline constexpr uint8_t round6_pattern[8][8] = {
  {0, 2, 0, 2, 0, 2, 0, 2}, {3, 1, 3, 1, 3, 1, 3, 1}, {0, 2, 0, 2, 0, 2, 0, 2}, {3, 1, 3, 1, 3, 1, 3, 1},
  {0, 2, 0, 2, 0, 2, 0, 2}, {3, 1, 3, 1, 3, 1, 3, 1}, {0, 2, 0, 2, 0, 2, 0, 2}, {3, 1, 3, 1, 3, 1, 3, 1}};

// The values of one light that stay the same along a row. For a flat camera `square` and `along` are the parts of the
// squared distance and of the distance along the axis that do not change with the depth.
struct Row {
  float square, cross, along;
};
inline Row flat_row_of(const Light &light, float v) noexcept {
  return {light.fixed + v * (v * light.square_y - light.cross_y), 0, v * light.along_y - light.along_fixed};
}
inline Row row_of(const Light &light, float v) noexcept {
  return {light.square + v * v * light.square_y, light.cross + v * light.cross_y, light.along + v * light.along_y};
}

template<class V>
typename V::F32 reciprocal(typename V::F32 value) noexcept {
  const auto estimate = V::reciprocal_estimate(value);
  return V::multiply(estimate, V::subtract(V::all(2.0f), V::multiply(value, estimate)));
}

// What Measure takes for a stored depth.
template<class V, bool Flat>
typename V::F32 stored_place(typename V::F32 depth) noexcept {
  if constexpr(Flat) return depth;
  else return reciprocal<V>(depth);
}

// Where a place is in the cone, in two numbers that change evenly from pixel to pixel on a flat surface: `edge`
// goes from 0 at the outer cone to edge_one at the inner one and on beyond both, and `fade` from 0 at the
// light's range to 32767 at the lamp.
inline constexpr float edge_one = 1024.0f;
inline constexpr int16_t rough_limit = 48;
template<class V, bool Flat>
struct Measure {
  // For a flat camera `cross`, `fixed` and `along_fixed` hold what changes with the depth: the light's cross, square and along.
  typename V::F32 square, cross, along, square_x, cross_x, along_x, fixed, along_fixed, edge_scale, edge_offset;
  Measure(const Light &light, const Row &row) noexcept
    : square(V::all(row.square)), cross(V::all(Flat ? light.cross : row.cross)), along(V::all(row.along)), square_x(V::all(light.square_x)), cross_x(V::all(light.cross_x)),
      along_x(V::all(light.along_x)), fixed(V::all(Flat ? light.square : light.fixed)), along_fixed(V::all(Flat ? light.along : light.along_fixed)),
      edge_scale(V::all(light.edge_scale * edge_one)), edge_offset(V::all(light.edge_offset * edge_one)) {}
  // Four places: `s` is one over their stored depth, or for a flat camera that depth, and `u` their distance from the screen's centre in pixels.
  void operator()(typename V::F32 s, typename V::F32 u, int16_t *edge, int16_t *fade) const noexcept {
    if constexpr(Flat) {
      const auto across = V::add(square, V::multiply(u, V::subtract(V::multiply(u, square_x), cross_x)));
      const auto distance2 = V::add(V::multiply(V::subtract(V::multiply(s, fixed), cross), s), across);
      store(distance2, V::add(V::multiply(s, along_fixed), V::add(along, V::multiply(u, along_x))), edge, fade);
      return;
    }
    const auto a = V::add(square, V::multiply(V::multiply(u, u), square_x));
    const auto b = V::add(cross, V::multiply(u, cross_x));
    const auto c = V::add(along, V::multiply(u, along_x));
    store(V::add(V::multiply(V::subtract(V::multiply(a, s), b), s), fixed), V::subtract(V::multiply(c, s), along_fixed), edge, fade);
  }

private:
  void store(typename V::F32 squared, typename V::F32 along_axis, int16_t *edge, int16_t *fade) const noexcept {
    const auto zero = V::all(0.0f);
    const auto distance2 = V::most(squared, V::all(1e-6f));
    const auto ahead = V::most(along_axis, zero);
    const auto cosine2 = V::multiply(V::multiply(ahead, ahead), reciprocal<V>(distance2));
    const auto inside = V::most(V::subtract(V::all(1.0f), distance2), zero);
    V::store_cut(edge, V::subtract(V::multiply(cosine2, edge_scale), edge_offset));
    V::store_cut(fade, V::multiply(V::multiply(inside, inside), V::all(32767.0f)));
  }
};

// Everything one row needs besides its pixels. A cell is `lanes` pixels, and node i is the first pixel of cell i.
template<int Width>
struct RowWork {
  static constexpr int cells = Width / lanes, nodes = (cells + 1 + 7) / 8 * 8;
  // One more entry on each side, so a cell's neighbours always exist.
  struct Nodes {
    int16_t edge[nodes + 8], fade[nodes + 8], bend[nodes + 8];
    // Not 0 where the nodes do not tell enough about a cell, so each of its pixels is measured.
    uint8_t exact[nodes + 8];
  };
  Nodes light[max_spot_lights3d];
  Row row[max_spot_lights3d];
  // The cells with something to do.
  int first, last;
  uint16_t depth[nodes];
  float inverse[nodes];
  // -1 for a cell whose depth is even enough to work with its nodes alone, 0 for any other; offset by one.
  int16_t flat[nodes + 16];
  // Per pixel: 1 where the depth leaves the line between two nodes, 2 for background.
  uint8_t odd[cells * lanes];
  // Per cell: the lights that shine on it, one bit each; 255 where its depth is uneven; and 0 where it is all background.
  uint8_t shining[nodes + 8], uneven[nodes + 8], seen[nodes + 8];
};

inline constexpr uint8_t first_bytes[16] = {255, 255, 255, 255, 255, 255, 255, 255};
inline constexpr int16_t eighths[lanes] = {0, 4096, 8192, 12288, 16384, 20480, 24576, 28672};
// 4 * x * (1 - x) for the same eighths: how far a curve bends away from the line at each pixel.
inline constexpr int16_t bow[lanes] = {0, 14336, 24576, 30720, 32767, 30720, 24576, 14336};

// Reads the depth of the cells [first, last) and finds the ones whose pixels lie on one flat surface.
template<class V, bool Flat, int Width>
void examine(const uint16_t *depth, int first, int last, RowWork<Width> &work) noexcept {
  constexpr int cells = RowWork<Width>::cells;
  for(int i = first; i <= last && i < cells; ++i) work.depth[i] = depth[i * lanes];
  // Past the picture's edge the surface goes on as it did.
  if(last == cells) work.depth[cells] = uint16_t(std::min(std::max(2 * int(depth[Width - 4]) - int(depth[Width - 8]), 0), 32767));
  const auto steps = V::load(eighths);
  const auto one = V::all_bytes(1), two = V::all_bytes(2);
  for(int i = first; i < last; ++i) {
    const auto stored = V::load(depth + i * lanes);
    const auto begin = V::all(reinterpret_cast<const int16_t *>(work.depth + i)), end = V::all(reinterpret_cast<const int16_t *>(work.depth + i + 1));
    const auto line = V::add(begin, V::multiply_near(V::subtract(end, begin), steps));
    const auto allowed = Flat ? V::all(int16_t(2)) : V::add(V::template down<7>(begin), V::all(int16_t(1)));
    V::store(work.odd + i * lanes, V::either(V::both(V::above(V::distance(stored, line), allowed), one), V::both(V::zero(stored), two)));
  }
  for(int i = first; i < last; ++i) {
    uint32_t marks[2];
    std::memcpy(marks, work.odd + i * lanes, sizeof(marks));
    const uint32_t any = marks[0] | marks[1];
    work.flat[i + 1] = any ? 0 : -1;
    work.uneven[i] = any ? 255 : 0;
    work.seen[i] = (marks[0] & marks[1] & 0x02020202u) == 0x02020202u ? 0 : 255;
  }
}

// Measures one light at the nodes of the cells [begin, end) and notes the cells it may shine on.
template<class V, bool Flat, int Width>
void measure_row(const Light &light, const Row &row, int begin, int end, int first, int last, uint8_t bit, RowWork<Width> &work,
                 typename RowWork<Width>::Nodes &nodes) noexcept {
  const Measure<V, Flat> measure(light, row);
  // One node more on each side shows how the light bends across a cell.
  const int from = std::max(begin - 1, first) & ~3, to = std::min(end + 1, last);
  const float places[4] = {0, lanes, 2 * lanes, 3 * lanes};
  auto u = V::add(V::load(places), V::all(float(from * lanes - Width / 2) + 0.5f));
  for(int i = from; i <= to; i += 4) {
    measure(V::load(work.inverse + i), u, nodes.edge + i + 1, nodes.fade + i + 1);
    u = V::add(u, V::all(float(4 * lanes)));
  }
  const auto zero = V::all(int16_t(0));
  const auto mark = V::all_bytes(bit);
  for(int i = begin; i < end; i += 8) {
    const auto before = V::load(nodes.edge + i), left = V::load(nodes.edge + i + 1);
    const auto right = V::load(nodes.edge + i + 2), after = V::load(nodes.edge + i + 3);
    // Half the second difference on either side. A side whose cell leaves the surface borrows the other one's.
    const auto back_flat = V::load(work.flat + i), ahead_flat = V::load(work.flat + i + 2), every = V::all(int16_t(-1));
    const auto back = V::both(V::add(V::half_difference(before, left), V::half_difference(right, left)), back_flat);
    const auto ahead = V::both(V::add(V::half_difference(left, right), V::half_difference(after, right)), ahead_flat);
    const auto sum = V::half_sum(V::add(back, V::both(ahead, V::subtract(every, back_flat))),
                                 V::add(ahead, V::both(back, V::subtract(every, ahead_flat))));
    const auto bend = V::template down<2>(V::subtract(zero, sum));
    V::store(nodes.bend + i, bend);
    // Where the two sides disagree the light does not follow a simple curve, as in a pool of a few pixels or close to the
    // lamp, and every pixel is measured.
    const auto unlike = V::distance(back, ahead);
    const auto brightest = V::add(V::add(V::most(left, right), V::most(bend, zero)), unlike);
    const auto fade = V::most(V::load(nodes.fade + i + 1), V::load(nodes.fade + i + 2));
    const auto lit = V::both(V::above(brightest, zero), V::above(fade, zero));
    const auto lonely = V::zero(V::half_sum(back_flat, ahead_flat));
    const auto uneven = V::load(work.uneven + i);
    V::store(nodes.exact + i, V::either(uneven, V::either(V::above(unlike, V::all(rough_limit)), lonely)));
    const auto shining = V::both(V::both(V::either(lit, uneven), V::load(work.seen + i)), V::both(mark, V::load(first_bytes + 8 - std::min(end - i, 8))));
    V::store(work.shining + i, V::either(V::load(work.shining + i), shining));
  }
}

// The light's brightness from 0 to 32767 for eight pixels, from their places in the cone.
template<class V>
typename V::I16 shape(typename V::I16 edge, typename V::I16 fade) noexcept {
  const auto e = V::template up<5>(V::least(V::most(edge, V::all(int16_t(0))), V::all(int16_t(edge_one))));
  const auto ramp = V::template up<2>(V::multiply(V::multiply(e, e), V::subtract(V::all(int16_t(24576)), V::template down<1>(e))));
  return V::multiply(ramp, fade);
}
template<class V, int Width>
typename V::I16 cell_level(const typename RowWork<Width>::Nodes &nodes, int i) noexcept {
  const auto steps = V::load(eighths);
  const auto edge = V::all(nodes.edge + i + 1), fade = V::all(nodes.fade + i + 1);
  const auto line = V::add(edge, V::multiply(V::subtract(V::all(nodes.edge + i + 2), edge), steps));
  return shape<V>(V::add(line, V::multiply(V::all(nodes.bend + i), V::load(bow))),
                  V::add(fade, V::multiply(V::subtract(V::all(nodes.fade + i + 2), fade), steps)));
}
// The same where the depth is uneven: every pixel is measured on its own, and background stays dark.
template<class V, bool Flat>
#if defined(__GNUC__)
__attribute__((noinline))
#endif
void exact_level(const Light &light, const Row &row, const uint16_t *depth, float u, int16_t *level) noexcept {
  const Measure<V, Flat> measure(light, row);
  uint16_t stored[lanes];
  int16_t edge[lanes], fade[lanes];
  for(int i = 0; i < lanes; ++i) stored[i] = std::max(depth[i], uint16_t(1));
  constexpr float places[4] = {0, 1, 2, 3};
  for(int i = 0; i < lanes; i += 4)
    measure(stored_place<V, Flat>(V::load_depth(stored + i)), V::add(V::load(places), V::all(u + float(i))), edge + i, fade + i);
  V::store(level, shape<V>(V::load(edge), V::load(fade)));
  for(int i = 0; i < lanes; ++i) if(!depth[i]) level[i] = 0;
}

// Brightens eight pixels. Each channel is scaled from inside the range of shades it may have been rounded from,
// as close to grey as that range allows: a dark surface would otherwise light up in the colours of its rounding.
// The result is rounded with the pattern; a pixel without light keeps its exact colour.
template<class V>
void brighten(uint16_t *pixels, typename V::I16 high, typename V::I16 middle, typename V::I16 low, typename V::U8 round5, typename V::U8 round6) noexcept {
  const auto bytes = V::load_pixels(pixels);
  const auto seven = V::all_bytes(7), three = V::all_bytes(3);
  const auto h = V::both(bytes.high, V::all_bytes(0xf8)), l = V::template up<3>(bytes.low);
  const auto m = V::both(V::template follow<3>(V::template up<5>(bytes.high), bytes.low), V::all_bytes(0xfc));
  const auto four = V::all_bytes(4), half = V::all_bytes(2);
  const auto grey = V::half_sum(V::half_sum(V::either(h, four), V::either(l, four)), V::either(m, half));
  const auto add = [&](typename V::I16 gain, typename V::U8 own, typename V::U8 spare, typename V::U8 round) {
    const auto base = V::least(V::most(grey, own), V::either(own, spare));
    return V::add(V::add(own, V::narrow(V::multiply(gain, V::widen(base)))), round);
  };
  const auto lit_h = add(high, h, seven, round5), lit_m = add(middle, m, three, round6), lit_l = add(low, l, seven, round5);
  V::store_pixels(pixels, V::template follow<3>(V::template up<3>(lit_m), lit_l), V::template follow<5>(lit_h, lit_m));
}

// Finds the cells of row `y` that lights may reach, and measures the lights at their nodes. `depth` starts at the row.
template<class V, bool Flat = false, int Width, int Height>
void begin_row(const uint16_t *depth, int y, const Lights<Width, Height> &lights, RowWork<Width> &work) noexcept {
  int first = RowWork<Width>::cells, last = 0;
  for(int i = 0; i < lights.count; ++i) {
    const auto span = lights.spans[i][y];
    if(span.left >= span.right) continue;
    first = std::min(first, int(span.left));
    last = std::max(last, int(span.right));
  }
  work.first = first;
  work.last = last;
  if(first >= last) return;
  // The nodes are measured four at a time.
  const int from = first & ~3;
  for(int i = from; i < first; ++i) work.depth[i] = 1;
  for(int i = last + 1; i < RowWork<Width>::nodes && i < last + 5; ++i) work.depth[i] = 1;
  examine<V, Flat>(depth, first, last, work);
  work.flat[first] = work.flat[last + 1] = 0;
  for(int i = from; i <= last; i += 4) V::store(work.inverse + i, stored_place<V, Flat>(V::most(V::load_depth(work.depth + i), V::all(1.0f))));
  std::fill(work.shining + first, work.shining + last, uint8_t(0));
  const float v = float(Height / 2 - y) - 0.5f;
  for(int i = 0; i < lights.count; ++i) {
    const auto span = lights.spans[i][y];
    if(span.left >= span.right) continue;
    work.row[i] = Flat ? flat_row_of(lights.lights[i], v) : row_of(lights.lights[i], v);
    measure_row<V, Flat>(lights.lights[i], work.row[i], span.left, span.right, first, last, uint8_t(1 << i), work, work.light[i]);
  }
}
// How bright light `i` is on the pixels of a cell it shines on.
template<class V, bool Flat = false, int Width, int Height>
typename V::I16 level_at(const uint16_t *depth, const Lights<Width, Height> &lights, const RowWork<Width> &work, int i, int cell) noexcept {
  if(!work.light[i].exact[cell]) return cell_level<V, Width>(work.light[i], cell);
  int16_t levels[lanes];
  exact_level<V, Flat>(lights.lights[i], work.row[i], depth + cell * lanes, float(cell * lanes - Width / 2) + 0.5f, levels);
  return V::load(levels);
}

// Lights the rows [first_row, first_row + rows); `pixels` and `depth` start at the first of them.
template<class V, bool Flat = false, int Width, int Height>
void light_rows(uint16_t *pixels, const uint16_t *depth, int first_row, int rows, const Lights<Width, Height> &lights) noexcept {
  static_assert(Width / 2 % lanes == 0, "the rounding pattern is placed from the screen's centre");
  RowWork<Width> work;
  for(int y = first_row; y < first_row + rows; ++y, pixels += Width, depth += Width) {
    begin_row<V, Flat>(depth, y, lights, work);
    const auto round5 = V::load(round5_pattern[(y - Height / 2) & 7]), round6 = V::load(round6_pattern[(y - Height / 2) & 7]);
    for(int cell = work.first; cell < work.last; ++cell) {
      unsigned shining = work.shining[cell];
      if(!shining) continue;
      int i = 0;
      for(; !(shining & 1); shining >>= 1) ++i;
      const Light *light = lights.lights + i;
      auto level = level_at<V, Flat>(depth, lights, work, i, cell);
      auto high = V::multiply(level, V::all(&light->high)), middle = V::multiply(level, V::all(&light->middle));
      auto low = V::multiply(level, V::all(&light->low));
      // The light of several lamps is added before it meets the pixels.
      while(shining >>= 1) {
        ++i;
        if(!(shining & 1)) continue;
        light = lights.lights + i;
        level = level_at<V, Flat>(depth, lights, work, i, cell);
        high = V::add(high, V::multiply(level, V::all(&light->high)));
        middle = V::add(middle, V::multiply(level, V::all(&light->middle)));
        low = V::add(low, V::multiply(level, V::all(&light->low)));
      }
      brighten<V>(pixels + cell * lanes, high, middle, low, round5, round6);
    }
  }
}
template<int Width, int Height>
void light_band(uint16_t *pixels, const uint16_t *depth, int first_row, int rows, const Lights<Width, Height> &lights) noexcept {
  if(lights.flat) light_rows<Lanes, true>(pixels, depth, first_row, rows, lights);
  else light_rows<Lanes>(pixels, depth, first_row, rows, lights);
}

}
