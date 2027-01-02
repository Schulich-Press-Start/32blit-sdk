#include "reproject_3d.hpp"

#include "../three_d/billboard_math.hpp"
#include "../three_d/detail/fog.hpp"
#include "../three_d/detail/sky.hpp"
#include "../three_d/detail/sky_picture.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace sdk {
BLIT3D_VARIANT_BEGIN
namespace reproject_detail {
namespace {
  struct V3 { float x, y, z; };
  V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
  V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
  V3 mul(V3 a, float k) { return {a.x * k, a.y * k, a.z * k}; }
  float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
  V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
  V3 normalize(V3 a) { return mul(a, 1.0f / std::sqrt(dot(a, a))); }
  V3 load(const float *v) { return {v[0], v[1], v[2]}; }
  void store(float *d, V3 v) { d[0] = v.x; d[1] = v.y; d[2] = v.z; }
  V3 vec(Vec3D v) { return {v.x, v.y, v.z}; }
  // Pixel i is centred at i + 0.5.
  constexpr float center = 0.5f;
  constexpr float pi = 3.14159265358979f;
  constexpr float degrees_per_radian = 180.0f / pi;
  // Splat positions are biased positive before truncation, so int() rounds down for pixels just off-screen.
  constexpr float floor_bias = 1024.0f;
  // splat_neon packs (key << 17) | pixel index into one 32-bit lane.
  constexpr size_t neon_max_pixels = size_t(1) << 17;

  Form form(V3 r, V3 dx, V3 dy, V3 d0, V3 t, float kz) { return {dot(r, dx), dot(r, dy), dot(r, d0), kz * dot(r, t)}; }

  inline uint16_t depth_key(float zn) { return uint16_t((zn < depth_numerator ? int(zn) : int(depth_numerator)) + 1); }

  inline void splat_pixel(const Map &m, float px, float py, uint16_t depth, uint16_t color, Target &t) {
    const float z = float(depth);
    const float W = m.w.dx * px + m.w.dy * py + m.w.c0 + m.w.dz * z;
    if(!(W > 1e-6f)) return;
    const float inv = 1.0f / W;
    const float sx = (m.x.dx * px + m.x.dy * py + m.x.c0 + m.x.dz * z) * inv;
    const float sy = (m.y.dx * px + m.y.dy * py + m.y.c0 + m.y.dz * z) * inv;
    if(!(sx > -1.0f && sx < float(t.width) + 1.0f && sy > -1.0f && sy < float(t.height) + 1.0f)) return;
    const int ix = int(sx + floor_bias) - int(floor_bias), iy = int(sy + floor_bias) - int(floor_bias);
    if(unsigned(ix) >= unsigned(t.width) || unsigned(iy) >= unsigned(t.height)) return;
    const uint16_t key = depth_key(z * m.depth_ratio * inv);
    const size_t k = size_t(iy) * size_t(t.width) + size_t(ix);
    if(key > t.key[k]) { t.key[k] = key; t.color[k] = color; }
  }

  // Whether the view ray through target pixel (x, y) misses the ground or meets it outside its mapped
  // area, where the renderer draws only the clear colour.
  bool beyond_ground(const Edge &edge, const Target &t, int x, int y) {
    const View &v = *edge.view;
    const Ground &g = *edge.ground;
    const float nx = ((float(x) + center) / (0.5f * float(t.width)) - 1.0f) / v.p0;
    const float ny = (1.0f - (float(y) + center) / (0.5f * float(t.height))) / v.p5;
    const float dy = v.f[1] + nx * v.s[1] + ny * v.u[1];
    // At or above the horizon.
    if(!(dy < 0)) return true;
    const float d = (g.y - v.eye[1]) / dy;
    const float hx = v.eye[0] + d * (v.f[0] + nx * v.s[0] + ny * v.u[0]);
    const float hz = v.eye[2] + d * (v.f[2] + nx * v.s[2] + ny * v.u[2]);
    return hx < g.min_x || hx > g.max_x || hz < g.min_z || hz > g.max_z;
  }

  // Gives an edge-run pixel the background when it looks past the ground; true when it did.
  inline bool fill_background(const Edge *edge, Target &t, int x, int y, size_t k) {
    if(!edge || !beyond_ground(*edge, t, x, y)) return false;
    const Ground &ground = *edge->ground;
    if(ground.picture) {
      const uint32_t pixel = effects::sky_picture_pixel(*ground.picture, x, y);
      t.color[k] = uint16_t(pixel >> 11 | (pixel & 0x7e0u) | pixel << 11);
    } else t.color[k] = ground.sky ? ground.sky[y].pixels[x & 7] : ground.background;
    t.key[k] = 1;
    return true;
  }

  // True when none of the four 16-bit keys in `four` is zero.
  inline bool all_filled(uint64_t four) {
    return !((four - 0x0001000100010001ull) & ~four & 0x8000800080008000ull);
  }

  // Row-wise fill of hole runs from the farther end; returns the number of rows that had no pixels
  // (left unfilled). With `cracks`, a hole whose pixels just above and below are both filled is a
  // one-row crack (moving forward stretches the ground) and takes the farther of those two instead
  // of stretching its row neighbours across the crack. With `edge`, a run on a screen edge takes the
  // background where it looks past the ground.
  int fill_row_runs(Target &t, bool cracks, const Edge *edge) {
    const int w = t.width, h = t.height;
    int empty = 0;
    for(int y = 0; y < h; ++y) {
      uint16_t *key = t.key + size_t(y) * size_t(w);
      uint16_t *color = t.color + size_t(y) * size_t(w);
      const uint16_t *above = cracks && y > 0 ? key - w : nullptr;
      const uint16_t *below = cracks && y + 1 < h ? key + w : nullptr;
      for(int x = 0; x < w;) {
        uint64_t four;
        if(x + 4 <= w) {
          std::memcpy(&four, key + x, sizeof(four));
          if(all_filled(four)) { x += 4; continue; }
        }
        if(key[x]) { ++x; continue; }
        const int a = x;
        while(x < w && !key[x]) ++x;
        const int left = a - 1, right = x < w ? x : -1;
        if(left < 0 && right < 0) { ++empty; break; }
        // Disocclusions expose what lay behind: prefer the farther (smaller key) side.
        const int pick = left < 0 ? right : right < 0 ? left : (key[left] <= key[right] ? left : right);
        const Edge *open_edge = left < 0 || right < 0 ? edge : nullptr;
        for(int i = a; i < x; ++i) {
          if(fill_background(open_edge, t, i, y, size_t(y) * size_t(w) + size_t(i))) continue;
          if(above && below && above[i] && below[i]) {
            const bool up = above[i] <= below[i];
            color[i] = up ? color[i - w] : color[i + w];
            key[i] = up ? above[i] : below[i];
          } else {
            color[i] = color[pick];
            key[i] = key[pick];
          }
        }
      }
    }
    return empty;
  }

  // Fills rows [a, b) of column x from the farther of the pixels just above and below the run. With
  // `cracks`, a hole whose pixels just left and right are both filled is a one-column crack and takes
  // the farther of those two instead. With `edge`, a run on the top or bottom edge takes the
  // background where it looks past the ground.
  void fill_column_run(Target &t, int x, int a, int b, bool cracks, const Edge *edge) {
    const size_t w = size_t(t.width);
    const int above = a - 1, below = b < t.height ? b : -1;
    const size_t pa = size_t(above) * w + size_t(x), pb = size_t(below) * w + size_t(x);
    const size_t pick = above < 0 ? pb : below < 0 ? pa : (t.key[pa] <= t.key[pb] ? pa : pb);
    const bool sides = cracks && x > 0 && x + 1 < t.width;
    const Edge *open_edge = above < 0 || below < 0 ? edge : nullptr;
    for(int y = a; y < b; ++y) {
      const size_t k = size_t(y) * w + size_t(x);
      if(fill_background(open_edge, t, x, y, k)) continue;
      if(sides && t.key[k - 1] && t.key[k + 1]) {
        const size_t from = t.key[k - 1] <= t.key[k + 1] ? k - 1 : k + 1;
        t.color[k] = t.color[from];
        t.key[k] = t.key[from];
      } else if(above >= 0 || below >= 0) {
        t.color[k] = t.color[pick];
        t.key[k] = t.key[pick];
      }
    }
  }

  // Column-wise fill in one row-major sweep: each column remembers where its open hole run started,
  // and a word of four filled pixels with no open run is skipped. Returns the number of columns that
  // had no pixels (left unfilled, apart from crack pixels filled from the sides).
  int fill_columns(Target &t, bool cracks, const Edge *edge) {
    const int w = t.width;
    int16_t start[max_fill_width];
    std::fill_n(start, w, int16_t(-1));
    for(int y = 0; y < t.height; ++y) {
      const uint16_t *key = t.key + size_t(y) * size_t(w);
      for(int x = 0; x < w;) {
        if(x + 4 <= w) {
          uint64_t four, open;
          std::memcpy(&four, key + x, sizeof(four));
          std::memcpy(&open, start + x, sizeof(open));
          // Four filled pixels and four columns with no open run (every start is negative).
          if(all_filled(four) && (open & 0x8000800080008000ull) == 0x8000800080008000ull) { x += 4; continue; }
        }
        if(!key[x]) {
          if(start[x] < 0) start[x] = int16_t(y);
        } else if(start[x] >= 0) {
          fill_column_run(t, x, start[x], y, cracks, edge);
          start[x] = -1;
        }
        ++x;
      }
    }
    int empty = 0;
    for(int x = 0; x < w; ++x) {
      if(start[x] < 0) continue;
      if(start[x] == 0) ++empty;
      fill_column_run(t, x, start[x], t.height, cracks, edge);
    }
    return empty;
  }

  bool background_at(const Source &src, size_t k, size_t &hint, uint16_t &colour) {
    if(src.depth[k]) return false;
    hint = k;
    colour = src.color[k];
    return true;
  }

  // Keep both interpretations until the run ends: only then is its far screen edge known.
  struct QualityRun {
    uint32_t missing = 0, edge_missing = 0;
    uint16_t span = 0, maximum = 0, edge_span = 0, edge_maximum = 0;
    int start = -1;
  };

  void extend_quality(uint32_t &missing, uint16_t &span, uint16_t &maximum, bool unreliable) noexcept {
    if(!unreliable) { span = 0; return; }
    ++missing;
    ++span;
    maximum = std::max(maximum, span);
  }

  void inspect_hole(QualityRun &run, const Target &t, int x, int y, bool crack, const Edge *edge) noexcept {
    extend_quality(run.missing, run.span, run.maximum, !crack);
    const bool background = !crack && edge && beyond_ground(*edge, t, x, y);
    extend_quality(run.edge_missing, run.edge_span, run.edge_maximum, !crack && !background);
  }

  void merge_quality(WarpQuality &quality, const QualityRun &run, bool edge) noexcept {
    quality.missing_pixels += edge ? run.edge_missing : run.missing;
    quality.max_fill_span_px = std::max(quality.max_fill_span_px, edge ? run.edge_maximum : run.maximum);
  }
}

View make_view(const Camera3DValue &camera, int width, int height) {
  View v{};
  const V3 eye = vec(camera.position);
  const V3 f = normalize(sub(vec(camera.target), eye));
  const V3 s = normalize(cross(f, vec(camera.up)));
  const V3 u = cross(s, f);
  store(v.eye, eye); store(v.s, s); store(v.u, u); store(v.f, f);
  const float aspect = camera.aspect_ratio > 0 ? camera.aspect_ratio : float(width) / float(height);
  const float half = camera.fov_degrees * 0.5f / degrees_per_radian;
  v.p5 = std::cos(half) / std::sin(half);
  v.p0 = v.p5 / aspect;
  v.near_plane = camera.near_plane;
  return v;
}

Map make_map(const View &a, int sw, int sh, const View &b, int dw, int dh) {
  const float hw = float(sw) * 0.5f, hh = float(sh) * 0.5f;
  const float hw2 = float(dw) * 0.5f, hh2 = float(dh) * 0.5f;
  const V3 s = load(a.s), u = load(a.u), f = load(a.f);
  // World point of source pixel (px, py) at view depth w: eye + w * (px*dx + py*dy + d0).
  const V3 dx = mul(s, 1.0f / (hw * a.p0));
  const V3 dy = mul(u, -1.0f / (hh * a.p5));
  const V3 d0 = add(sub(f, mul(s, 1.0f / a.p0)), mul(u, 1.0f / a.p5));
  const V3 t = sub(load(a.eye), load(b.eye));
  // 1 / view depth = raw depth * kz.
  const float kz = 1.0f / (depth_numerator * a.near_plane);
  const V3 s2 = load(b.s), u2 = load(b.u), f2 = load(b.f);
  const V3 rx = add(mul(f2, hw2), mul(s2, hw2 * b.p0));
  const V3 ry = sub(mul(f2, hh2), mul(u2, hh2 * b.p5));
  return {form(rx, dx, dy, d0, t, kz), form(ry, dx, dy, d0, t, kz), form(f2, dx, dy, d0, t, kz),
          b.near_plane / a.near_plane};
}

namespace {
  constexpr uint16_t held_bit = 0x8000;
  // No surface of the world is nearer, as a depth or as a key.
  constexpr uint16_t nearest = 0x7fff;
}

void split_held(const uint16_t *color, uint16_t *depth, int width, int first, int end, uint16_t *held_color, uint16_t *held_depth) {
  const size_t from = size_t(first) * size_t(width), to = size_t(end) * size_t(width);
  std::copy(color + from, color + to, held_color + from);
  for(size_t i = from; i < to; ++i) {
    const uint16_t value = depth[i];
    held_depth[i] = value & held_bit ? value : uint16_t(0);
    depth[i] = value & held_bit ? nearest : value;
  }
}

void fill_behind_held(uint16_t *color, uint16_t *depth, int width, int first, int end) {
  for(int y = first; y < end; ++y) {
    uint16_t *c = color + size_t(y) * size_t(width), *d = depth + size_t(y) * size_t(width);
    for(int x = 0; x < width;) {
      if(d[x] != nearest) { ++x; continue; }
      const int left = x;
      while(x < width && d[x] == nearest) ++x;
      // The gap is [left, x), and the world goes on up to `right`.
      int right = x;
      while(right < width && d[right] != nearest) ++right;
      if(!left && right == x) {
        // Nothing of the world is in this row.
        if(y) {
          std::copy(c - width, c, c);
          std::copy(d - width, d, d);
        }
        continue;
      }
      for(int i = left; i < x; ++i) {
        const int past_left = i - left, past_right = x - 1 - i;
        const bool mirror_left = left && (right == x || past_left <= past_right);
        const int from = mirror_left ? std::max(left - 1 - past_left, 0) : std::min(x + past_right, right - 1);
        c[i] = c[from];
        d[i] = d[from];
      }
    }
  }
}

void paste_held(const uint16_t *held_color, const uint16_t *held_depth, int width, int first, int end, int x, int y, Target &target) {
  for(int row = std::max(first - y, 0); row < std::min(end - y, target.height); ++row) {
    const size_t from = size_t(row + y) * size_t(width) + size_t(x), to = size_t(row) * size_t(target.width);
    for(size_t i = 0; i < size_t(target.width); ++i) if(held_depth[from + i]) {
      target.color[to + i] = held_color[from + i];
      target.key[to + i] = nearest;
    }
  }
}

void clear_keys(Target &t) {
  std::memset(t.key, 0, size_t(t.width) * size_t(t.height) * sizeof(uint16_t));
}

void splat(const Source &src, const Map &m, Target &t) {
  const int sw = src.width, sh = src.height, dw = t.width, dh = t.height;
  const float bias = 0.5f - center + floor_bias;
  const float fw = float(dw), fh = float(dh);
  for(int y = 0; y < sh; ++y) {
    const uint16_t *zrow = src.depth + size_t(y) * size_t(sw);
    const uint16_t *crow = src.color + size_t(y) * size_t(sw);
    const float py = float(y) + center;
    float gx = m.x.dx * center + m.x.dy * py + m.x.c0;
    float gy = m.y.dx * center + m.y.dy * py + m.y.c0;
    float gw = m.w.dx * center + m.w.dy * py + m.w.c0;
    for(int x = 0; x < sw; ++x, gx += m.x.dx, gy += m.y.dx, gw += m.w.dx) {
      const float z = float(zrow[x]);
      const float W = gw + m.w.dz * z;
      if(!(W > 1e-6f)) continue;
      const float inv = 1.0f / W;
      const float sx = (gx + m.x.dz * z) * inv, sy = (gy + m.y.dz * z) * inv;
      if(!(sx > -1.0f && sx < fw + 1.0f && sy > -1.0f && sy < fh + 1.0f)) continue;
      const int ix = int(sx + bias) - int(floor_bias), iy = int(sy + bias) - int(floor_bias);
      if(unsigned(ix) >= unsigned(dw) || unsigned(iy) >= unsigned(dh)) continue;
      const uint16_t key = depth_key(z * m.depth_ratio * inv);
      const size_t k = size_t(iy) * size_t(dw) + size_t(ix);
      if(key > t.key[k]) {
        t.key[k] = key;
        t.color[k] = crow[x];
      }
    }
  }
}

bool neon_fits(const Source &source, const Target &target) noexcept {
  return source.width % 4 == 0 && size_t(target.width) * size_t(target.height) <= neon_max_pixels;
}

#if defined(__ARM_NEON)
namespace {
  // One lane of splat_neon: (key << 17) | (y * w + x), or 0 for a rejected lane (key 0 never wins).
  inline void scatter(uint16_t *keys, uint16_t *colors, uint32_t v, uint16_t color) {
    const uint32_t k = v & 0x1FFFFu;
    const uint16_t candidate = uint16_t(v >> 17);
    if(candidate > keys[k]) { keys[k] = candidate; colors[k] = color; }
  }
}

void splat_neon(const Source &src, const Map &m, Target &t) {
  const int sw = src.width, sh = src.height;
  const float32x4_t bias = vdupq_n_f32(0.5f - center + floor_bias);
  // W > 1e-6 as a signed-integer compare of the float bits (negative W has the sign bit set):
  // GCC lowers vcgtq_f32 to four scalar VFP compares without -ffast-math.
  const int32x4_t eps_bits = vdupq_n_s32(0x358637bd);
  const float lanes[4] = {0, 1, 2, 3};
  const float32x4_t lane = vld1q_f32(lanes);
  const int32x4_t offset = vdupq_n_s32(int32_t(floor_bias));
  const uint32x4_t key_max = vdupq_n_u32(uint32_t(depth_numerator)), one = vdupq_n_u32(1);
  const uint32x4_t wv = vdupq_n_u32(uint32_t(t.width)), hv = vdupq_n_u32(uint32_t(t.height));
  const float32x4_t step_x = vdupq_n_f32(4 * m.x.dx), step_y = vdupq_n_f32(4 * m.y.dx), step_w = vdupq_n_f32(4 * m.w.dx);
  for(int y = 0; y < sh; ++y) {
    const uint16_t *zrow = src.depth + size_t(y) * size_t(sw);
    const uint16_t *crow = src.color + size_t(y) * size_t(sw);
    const float py = float(y) + center;
    float32x4_t gx = vmlaq_n_f32(vdupq_n_f32(m.x.dx * center + m.x.dy * py + m.x.c0), lane, m.x.dx);
    float32x4_t gy = vmlaq_n_f32(vdupq_n_f32(m.y.dx * center + m.y.dy * py + m.y.c0), lane, m.y.dx);
    float32x4_t gw = vmlaq_n_f32(vdupq_n_f32(m.w.dx * center + m.w.dy * py + m.w.c0), lane, m.w.dx);
    for(int x = 0; x < sw; x += 4) {
      const float32x4_t z = vcvtq_f32_u32(vmovl_u16(vld1_u16(zrow + x)));
      const float32x4_t W = vmlaq_n_f32(gw, z, m.w.dz);
      // One Newton step on the estimate: about 16 bits, under 0.01 px at 320 px.
      float32x4_t inv = vrecpeq_f32(W);
      inv = vmulq_f32(vrecpsq_f32(W, inv), inv);
      const float32x4_t sx = vmulq_f32(vmlaq_n_f32(gx, z, m.x.dz), inv);
      const float32x4_t sy = vmulq_f32(vmlaq_n_f32(gy, z, m.y.dz), inv);
      const uint32x4_t ix = vreinterpretq_u32_s32(vsubq_s32(vcvtq_s32_f32(vaddq_f32(sx, bias)), offset));
      const uint32x4_t iy = vreinterpretq_u32_s32(vsubq_s32(vcvtq_s32_f32(vaddq_f32(sy, bias)), offset));
      const uint32x4_t zn = vcvtq_u32_f32(vmulq_f32(vmulq_n_f32(z, m.depth_ratio), inv));
      const uint32x4_t front = vcgtq_s32(vreinterpretq_s32_f32(W), eps_bits);
      const uint32x4_t valid = vandq_u32(vandq_u32(vcltq_u32(ix, wv), vcltq_u32(iy, hv)), front);
      const uint32x4_t key = vaddq_u32(vminq_u32(zn, key_max), one);
      const uint32x4_t packed = vandq_u32(vorrq_u32(vshlq_n_u32(key, 17), vmlaq_u32(ix, iy, wv)), valid);
      scatter(t.key, t.color, vgetq_lane_u32(packed, 0), crow[x]);
      scatter(t.key, t.color, vgetq_lane_u32(packed, 1), crow[x + 1]);
      scatter(t.key, t.color, vgetq_lane_u32(packed, 2), crow[x + 2]);
      scatter(t.key, t.color, vgetq_lane_u32(packed, 3), crow[x + 3]);
      gx = vaddq_f32(gx, step_x); gy = vaddq_f32(gy, step_y); gw = vaddq_f32(gw, step_w);
    }
  }
}
#endif

void splat_blocks(const Source &src, const Map &m, Target &t) {
  const int sw = src.width, sh = src.height, dw = t.width, dh = t.height;
  for(int y = 0; y + 1 < sh; y += 2) {
    const uint16_t *z0 = src.depth + size_t(y) * size_t(sw);
    const uint16_t *z1 = z0 + sw;
    const uint16_t *c0 = src.color + size_t(y) * size_t(sw);
    const uint16_t *c1 = c0 + sw;
    // The block centre.
    const float py = float(y) + 1.0f;
    float gx = m.x.dx + m.x.dy * py + m.x.c0;
    float gy = m.y.dx + m.y.dy * py + m.y.c0;
    float gw = m.w.dx + m.w.dy * py + m.w.c0;
    const float step_x = 2 * m.x.dx, step_y = 2 * m.y.dx, step_w = 2 * m.w.dx;
    for(int x = 0; x + 1 < sw; x += 2, gx += step_x, gy += step_y, gw += step_w) {
      const unsigned za = z0[x], zb = z0[x + 1], zc = z1[x], zd = z1[x + 1];
      const unsigned hi = std::max(std::max(za, zb), std::max(zc, zd));
      const unsigned lo = std::min(std::min(za, zb), std::min(zc, zd));
      // Depths that differ by more than 1/64 are an edge inside the block: move each pixel on its own.
      if(hi - lo > (hi >> 6)) {
        const float px = float(x) + center, qy = float(y) + center;
        splat_pixel(m, px, qy, z0[x], c0[x], t);
        splat_pixel(m, px + 1, qy, z0[x + 1], c0[x + 1], t);
        splat_pixel(m, px, qy + 1, z1[x], c1[x], t);
        splat_pixel(m, px + 1, qy + 1, z1[x + 1], c1[x + 1], t);
        continue;
      }
      const float z = float(za + zb + zc + zd) * 0.25f;
      const float W = gw + m.w.dz * z;
      if(!(W > 1e-6f)) continue;
      const float inv = 1.0f / W;
      const float sx = (gx + m.x.dz * z) * inv, sy = (gy + m.y.dz * z) * inv;
      if(!(sx > -2.0f && sx < float(dw) + 2.0f && sy > -2.0f && sy < float(dh) + 2.0f)) continue;
      // Pixel (x, y)'s centre lands half a pixel up-left of the block centre.
      const int ix = int(sx + floor_bias - 0.5f) - int(floor_bias), iy = int(sy + floor_bias - 0.5f) - int(floor_bias);
      if(ix < -1 || iy < -1 || ix >= dw || iy >= dh) continue;
      const uint16_t key = depth_key(z * m.depth_ratio * inv);
      for(int j = 0; j < 2; ++j) {
        const int ty = iy + j;
        if(unsigned(ty) >= unsigned(dh)) continue;
        const uint16_t *colors = j ? c1 : c0;
        uint16_t *keys = t.key + size_t(ty) * size_t(dw);
        uint16_t *out = t.color + size_t(ty) * size_t(dw);
        for(int i = 0; i < 2; ++i) {
          const int tx = ix + i;
          if(unsigned(tx) >= unsigned(dw) || key <= keys[tx]) continue;
          keys[tx] = key;
          out[tx] = colors[x + i];
        }
      }
    }
  }
}

void fill_rows(Target &t) { fill_row_runs(t, false, nullptr); }

namespace {
enum class Rotate { ColorAndDepth, Coverage, Color };
template<Rotate mode>
void rotate(const Source &src, const Map &m, Target &t) {
  // Exact at every 16th pixel and linear between: a turn that stays near the guard band bends a row
  // by a few hundredths of a pixel over that distance.
  constexpr int span = 16;
  constexpr float fixed = 65536.0f;
  const int sw = src.width, sh = src.height, dw = t.width, dh = t.height;
  const float bias = 0.5f - center;
  const float limit_x = float(sw), limit_y = float(sh);
  for(int y = 0; y < dh; ++y) {
    const float py = float(y) + center;
    const float gx = m.x.dx * center + m.x.dy * py + m.x.c0;
    const float gy = m.y.dx * center + m.y.dy * py + m.y.c0;
    const float gw = m.w.dx * center + m.w.dy * py + m.w.c0;
    uint16_t *color = t.color + size_t(y) * size_t(dw), *key = t.key + size_t(y) * size_t(dw);
    for(int from = 0; from < dw; from += span) {
      const int count = std::min(span, dw - from);
      const float a = float(from), b = float(from + count);
      const float wa = gw + m.w.dx * a, wb = gw + m.w.dx * b;
      // Turned past a right angle: nothing of the source is there.
      if(!(wa > 0.05f && wb > 0.05f)) continue;
      const float ia = 1.0f / wa, ib = 1.0f / wb;
      const float ua = (gx + m.x.dx * a) * ia + bias, ub = (gx + m.x.dx * b) * ib + bias;
      const float va = (gy + m.y.dx * a) * ia + bias, vb = (gy + m.y.dx * b) * ib + bias;
      if(std::max(ua, ub) < 0 || std::min(ua, ub) >= limit_x || std::max(va, vb) < 0 || std::min(va, vb) >= limit_y) continue;
      if(std::fabs(ua) > 16000 || std::fabs(ub) > 16000 || std::fabs(va) > 16000 || std::fabs(vb) > 16000) continue;
      const bool inside = std::min(ua, ub) >= 0 && std::max(ua, ub) < limit_x - 1 && std::min(va, vb) >= 0 && std::max(va, vb) < limit_y - 1;
      if(mode == Rotate::Coverage && inside) {
        std::memset(key + from, 1, size_t(count) * sizeof(*key));
        continue;
      }
      const float each = fixed / float(count);
      int32_t u = int32_t(ua * fixed), v = int32_t(va * fixed);
      const int32_t du = int32_t((ub - ua) * each), dv = int32_t((vb - va) * each);
      // Raw depth is near / view depth, and both views share the eye, so it scales with w alone.
      const uint32_t depth_scale = uint32_t((wa + wb) * 0.5f / m.depth_ratio * 32768.0f);
      const auto copy = [&](int i, uint32_t ix, uint32_t iy) {
        if(mode == Rotate::Coverage) { key[i] = 1; return; }
        const size_t k = size_t(iy) * size_t(sw) + ix;
        color[i] = src.color[k];
        if(mode == Rotate::ColorAndDepth) key[i] = uint16_t(std::min((src.depth[k] * depth_scale) >> 15, uint32_t(depth_numerator)) + 1);
      };
      if(inside) {
        for(int i = from; i < from + count; ++i, u += du, v += dv) copy(i, uint32_t(u) >> 16, uint32_t(v) >> 16);
      } else {
        for(int i = from; i < from + count; ++i, u += du, v += dv) {
          const int32_t ix = u >> 16, iy = v >> 16;
          if(uint32_t(ix) < uint32_t(sw) && uint32_t(iy) < uint32_t(sh)) copy(i, uint32_t(ix), uint32_t(iy));
        }
      }
    }
  }
}

}

void rotate_view(const Source &src, const Map &m, Target &t) { rotate<Rotate::ColorAndDepth>(src, m, t); }
void rotate_coverage(const Source &src, const Map &m, Target &t) { rotate<Rotate::Coverage>(src, m, t); }
void rotate_color(const Source &src, const Map &m, Target &t) { rotate<Rotate::Color>(src, m, t); }

bool vertical_motion(const Source &src, const Map &m, int ox, int oy) {
  // Where the source's centre pixel lands, against where it would land with no camera change.
  const int x = src.width / 2, y = src.height / 2;
  const float z = float(src.depth[size_t(y) * size_t(src.width) + size_t(x)]);
  const float px = float(x) + center, py = float(y) + center;
  const float W = m.w.dx * px + m.w.dy * py + m.w.c0 + m.w.dz * z;
  if(!(W > 1e-6f)) return false;
  const float dx = (m.x.dx * px + m.x.dy * py + m.x.c0 + m.x.dz * z) / W - (px - float(ox));
  const float dy = (m.y.dx * px + m.y.dy * py + m.y.c0 + m.y.dz * z) / W - (py - float(oy));
  return std::fabs(dy) > std::fabs(dx);
}

void fill_holes(Target &t, bool vertical, const Edge &edge) {
  // Revealed areas run along the screen motion, so fill along it first. The other direction runs
  // only for lines that had no pixels at all (the leading edge past the guard band, or a crack
  // across the whole width); after it every hole is filled unless the target received nothing.
  const Edge *known = edge.view && edge.ground ? &edge : nullptr;
  if(vertical) {
    if(fill_columns(t, true, known)) fill_row_runs(t, false, known);
  } else if(fill_row_runs(t, true, known)) {
    fill_columns(t, false, known);
  }
}

bool find_background(const Source &src, size_t &hint, uint16_t &colour) {
  // The ground is a rectangle, so any background in the frame reaches its border: scanning only
  // the border keeps this to about 1200 reads.
  const size_t w = size_t(src.width), h = size_t(src.height);
  if(hint < w * h && background_at(src, hint, hint, colour)) return true;
  for(size_t x = 0; x < w; ++x)
    if(background_at(src, x, hint, colour) || background_at(src, (h - 1) * w + x, hint, colour)) return true;
  for(size_t y = 1; y + 1 < h; ++y)
    if(background_at(src, y * w, hint, colour) || background_at(src, y * w + w - 1, hint, colour)) return true;
  return false;
}

uint32_t count_holes(const Target &t) {
  uint32_t holes = 0;
  const size_t n = size_t(t.width) * size_t(t.height);
  for(size_t i = 0; i < n; ++i) holes += !t.key[i];
  return holes;
}

WarpQuality inspect_warp_quality(const Target &t, bool vertical, const Edge &edge) noexcept {
  const Edge *known = edge.view && edge.ground ? &edge : nullptr;
  WarpQuality quality;
  const int w = t.width, h = t.height;
  if(vertical) {
    // Four adjacent columns share the filled-word fast path, with bounded per-column state.
    for(int x = 0; x < w; x += 4) {
      QualityRun runs[4];
      const int lanes = std::min(4, w - x);
      unsigned open = 0;
      for(int y = 0; y < h; ++y) {
        const size_t k = size_t(y) * size_t(w) + size_t(x);
        if(lanes == 4) {
          uint64_t four;
          std::memcpy(&four, t.key + k, sizeof(four));
          if(all_filled(four)) {
            if(open) {
              for(int lane = 0; lane < 4; ++lane) {
                if(!(open & (1u << lane))) continue;
                merge_quality(quality, runs[lane], runs[lane].start == 0);
                runs[lane] = {};
              }
              open = 0;
            }
            continue;
          }
        }
        for(int lane = 0; lane < lanes; ++lane) {
          QualityRun &run = runs[lane];
          const unsigned bit = 1u << lane;
          const size_t pixel = k + size_t(lane);
          if(t.key[pixel]) {
            if(open & bit) {
              merge_quality(quality, run, run.start == 0);
              run = {};
              open &= ~bit;
            }
            continue;
          }
          if(!(open & bit)) { run.start = y; open |= bit; }
          const int column = x + lane;
          const bool crack = column > 0 && column + 1 < w && t.key[pixel - 1] && t.key[pixel + 1];
          inspect_hole(run, t, column, y, crack, known);
        }
      }
      for(int lane = 0; lane < lanes; ++lane)
        if(open & (1u << lane)) merge_quality(quality, runs[lane], true);
    }
  } else {
    // Entirely empty rows are skipped by the first fill pass. The second pass treats only a
    // top/bottom-connected block of these rows as an edge, not every empty row as background.
    WarpQuality empty_raw, empty_edge;
    int empty_start = -1;
    for(int y = 0; y < h; ++y) {
      const size_t row = size_t(y) * size_t(w);
      bool empty = true;
      for(int x = 0; x < w;) {
        if(x + 4 <= w) {
          uint64_t four;
          std::memcpy(&four, t.key + row + size_t(x), sizeof(four));
          if(all_filled(four)) { empty = false; x += 4; continue; }
        }
        if(t.key[row + size_t(x)]) { empty = false; ++x; continue; }
        QualityRun run;
        run.start = x;
        while(x < w && !t.key[row + size_t(x)]) ++x;
        const Edge *open_edge = run.start == 0 || x == w ? known : nullptr;
        for(int i = run.start; i < x; ++i) {
          const size_t k = row + size_t(i);
          const bool crack = y > 0 && y + 1 < h && t.key[k - size_t(w)] && t.key[k + size_t(w)];
          inspect_hole(run, t, i, y, crack, open_edge);
        }
        if(run.start == 0 && x == w) {
          if(empty_start < 0) empty_start = y;
          merge_quality(empty_raw, run, false);
          merge_quality(empty_edge, run, true);
        } else {
          merge_quality(quality, run, run.start == 0 || x == w);
        }
      }
      if(!empty && empty_start >= 0) {
        const WarpQuality &block = empty_start == 0 ? empty_edge : empty_raw;
        quality.missing_pixels += block.missing_pixels;
        quality.max_fill_span_px = std::max(quality.max_fill_span_px, block.max_fill_span_px);
        empty_raw = {};
        empty_edge = {};
        empty_start = -1;
      }
    }
    if(empty_start >= 0) {
      quality.missing_pixels += empty_edge.missing_pixels;
      quality.max_fill_span_px = std::max(quality.max_fill_span_px, empty_edge.max_fill_span_px);
    }
  }
  return quality;
}

bool warp_needs_refresh(WarpQuality quality, uint32_t pixel_count, uint16_t max_fill_span_px,
                        float max_missing_fraction) noexcept {
  const bool span_enabled = max_fill_span_px != 0;
  const bool fraction_enabled = max_missing_fraction > 0;
  if(!span_enabled && !fraction_enabled) return false;
  if(span_enabled && quality.max_fill_span_px <= max_fill_span_px) return false;
  return !fraction_enabled || float(quality.missing_pixels) > float(pixel_count) * max_missing_fraction;
}

void draw_overlay(const ScenePacket3D::Overlay &overlay, const Camera3DValue &camera, const View &v, Target &t,
                  const effects::Fog *fog) {
  const auto &value = overlay.value;
  if(!overlay.pixels || !overlay.width || !overlay.height || !value.visible || !value.opacity || value.clip_bottom >= 1)
    return;
  // Bottom-left, bottom-right, top-right, top-left.
  Vec3D corners[4];
  if(!billboard_corners3d(overlay.world, value, camera, corners)) return;
  const V3 eye = load(v.eye), s = load(v.s), u = load(v.u), f = load(v.f);
  const float hw = float(t.width) * 0.5f, hh = float(t.height) * 0.5f;
  float sx[4], sy[4], depth = 0;
  for(int i = 0; i < 4; ++i) {
    const V3 d = sub(vec(corners[i]), eye);
    const float w = dot(d, f);
    if(!(w > v.near_plane)) return;
    sx[i] = (dot(d, s) * v.p0 / w + 1.0f) * hw;
    sy[i] = (1.0f - dot(d, u) * v.p5 / w) * hh;
    depth += w * 0.25f;
  }
  // Screen parallelogram from the top-left corner: a runs along the top edge, b down the left edge.
  const float ax = sx[2] - sx[3], ay = sy[2] - sy[3], bx = sx[0] - sx[3], by = sy[0] - sy[3];
  const float det = ax * by - ay * bx;
  if(std::fabs(det) < 1e-6f) return;
  const float inv = 1.0f / det;
  float min_x = sx[0], max_x = sx[0], min_y = sy[0], max_y = sy[0];
  for(int i = 1; i < 4; ++i) {
    min_x = std::min(min_x, sx[i]); max_x = std::max(max_x, sx[i]);
    min_y = std::min(min_y, sy[i]); max_y = std::max(max_y, sy[i]);
  }
  // Pixels whose centre lies inside the bounds.
  const int x0 = std::max(0, int(std::ceil(min_x - center))), x1 = std::min(t.width, int(std::ceil(max_x - center)));
  const int y0 = std::max(0, int(std::ceil(min_y - center))), y1 = std::min(t.height, int(std::ceil(max_y - center)));
  if(x0 >= x1 || y0 >= y1) return;
  const int source_w = value.source_width ? value.source_width : overlay.width;
  const int source_h = value.source_height ? value.source_height : overlay.height;
  const float rows = float(source_h) * (1.0f - value.clip_bottom);
  const uint16_t key = depth_key(depth_numerator * v.near_plane / depth);
  const uint32_t haze = fog ? effects::fog_amount_at(*fog, v.near_plane, depth) : 0;
  for(int py = y0; py < y1; ++py) {
    const float qy = float(py) + center - sy[3];
    uint16_t *key_row = t.key + size_t(py) * size_t(t.width);
    uint16_t *color_row = t.color + size_t(py) * size_t(t.width);
    for(int px = x0; px < x1; ++px) {
      const float qx = float(px) + center - sx[3];
      const float a = (qx * by - qy * bx) * inv, b = (ax * qy - ay * qx) * inv;
      if(!(a >= 0 && a < 1 && b >= 0 && b < 1)) continue;
      int tx = int(a * float(source_w));
      if(value.flip_x) tx = source_w - 1 - tx;
      const int ty = int(b * rows);
      const size_t texel = size_t(value.source_y + ty) * overlay.width + size_t(value.source_x + tx);
      if(overlay.alpha && overlay.alpha[texel] < value.alpha_cutoff) continue;
      if(key <= key_row[px]) continue;
      key_row[px] = key;
      const uint16_t color = overlay.pixels[texel];
      color_row[px] = haze ? effects::fogged(color, haze, effects::bayer[py & 7][px & 7], *fog) : color;
    }
  }
}

void RenderTimes::add(float ms) noexcept {
  samples_[next_] = ms;
  next_ = (next_ + 1) % 16;
  if(count_ < 16) ++count_;
  float sorted[16];
  std::copy(samples_, samples_ + count_, sorted);
  std::sort(sorted, sorted + count_);
  p75_ = sorted[(count_ * 3 + 3) / 4 - 1];
}

AdaptiveStep adaptive_step(bool warping, const RenderTimes &times, uint64_t since_switch_ms, float on_ms,
                           float off_ms, uint32_t dwell_ms) noexcept {
  // Four samples before the first decision, so one slow frame at a load does not switch.
  constexpr unsigned min_samples = 4;
  if(times.count() < min_samples || since_switch_ms < dwell_ms) return AdaptiveStep::Stay;
  if(!warping && times.p75() > on_ms) return AdaptiveStep::Warp;
  if(warping && times.p75() < off_ms) return AdaptiveStep::Native;
  return AdaptiveStep::Stay;
}

bool SeamHold::request(uint32_t ms, float render_ms, uint64_t now_ns, uint64_t epoch) noexcept {
  // Without a measured render time assume a slow one, so the hold starts early rather than late.
  constexpr float unknown_render_ms = 50;
  // One display refresh at 60 Hz.
  constexpr float refresh_ms = 17;
  // About how long a map load takes on the measured device.
  constexpr float load_ms = 40;
  const float render = render_ms > 0 ? render_ms : unknown_render_ms;
  // Two renders ahead of the load: the one running now and the look-ahead, both finished before
  // the load locks the renderer.
  if(held_ || float(ms) > 2.0f * render + refresh_ms) return false;
  held_ = true;
  start_ns_ = now_ns;
  epoch_ = epoch;
  // The look-ahead frame is shown from about the load until the new scene's first render (the
  // load plus one render): aim it at the middle of that span.
  lead_ms_ = float(ms) + (load_ms + render) * 0.5f;
  return true;
}

bool SeamHold::update(uint64_t now_ns, uint64_t epoch) noexcept {
  if(held_ && (epoch != epoch_ || now_ns - start_ns_ > timeout_ns)) held_ = false;
  return held_;
}
}
BLIT3D_VARIANT_END
}
