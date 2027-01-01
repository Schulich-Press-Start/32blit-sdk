#pragma once

#include "../three_d.hpp"
#include "../vec3d_math.hpp"
#include "fog.hpp"
// billboard_span.hpp, as the billboard patch stages it.
#include "BlitBillboardSpan.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#define BLIT3D_PARTICLE_NEON 1
#else
#define BLIT3D_PARTICLE_NEON 0
#endif

// Draws particles as camera-facing alpha billboards of one colour each. They face the camera exactly, so a
// particle is an upright square with one depth, and its image is a coverage map. That removes the texture
// colour, the perspective divide and the triangle setup of an ordinary billboard; blending uses the same
// arithmetic (billboard_span.hpp).
//
// Painter::prepare() runs once per frame on one thread. draw() only reads, so any number of bands and
// lanes give the same picture.
namespace sdk::particle_detail {

inline constexpr int image_size = 64;
inline constexpr size_t most_particles = 4096;
inline constexpr float depth_numerator = billboard_span_detail::depth_limit;
// Below this radius in pixels the image would flicker between texels; the dot is then computed.
inline constexpr float smallest_image = 3;
// Longest streak in pixels.
inline constexpr float longest_streak = 64;

// A coverage map, and the first and last texel of each row that is not empty.
struct Image {
  uint8_t coverage[image_size * image_size];
  uint8_t first[image_size], last[image_size];

  void find_ends() noexcept {
    for(int y = 0; y < image_size; ++y) {
      const uint8_t *row = coverage + y * image_size;
      int from = 0, to = image_size - 1;
      while(from <= to && !row[from]) ++from;
      while(to >= from && !row[to]) --to;
      // An empty row has its ends the wrong way round.
      first[y] = uint8_t(from > to ? 1 : from);
      last[y] = uint8_t(from > to ? 0 : to);
    }
  }
};

inline float smooth_step(float value) noexcept {
  value = std::clamp(value, 0.0f, 1.0f);
  return value * value * (3 - 2 * value);
}
inline void build_soft(Image &image) noexcept {
  for(int y = 0; y < image_size; ++y)
    for(int x = 0; x < image_size; ++x) {
      const float u = (float(x) + .5f) / (image_size / 2) - 1, v = (float(y) + .5f) / (image_size / 2) - 1;
      image.coverage[y * image_size + x] = uint8_t(smooth_step(1 - (u * u + v * v)) * 255 + .5f);
    }
  image.find_ends();
}
// A cloud of overlapping soft balls: lumpy inside, and never square at the edge.
inline void build_puff(Image &image, uint32_t seed) noexcept {
  struct Ball {
    float x, y, radius;
  } balls[11];
  const auto random = [&seed] {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return float(seed >> 8) * (1.0f / 16777216.0f);
  };
  balls[0] = {0, 0, .62f};
  for(int i = 1; i < 11; ++i) {
    // Balls sit on two rough rings around the middle one.
    const bool outer = i > 4;
    const float turn = (float(i) + random() * .7f) * (outer ? 6.2831853f / 6 : 6.2831853f / 4), reach = outer ? .5f + random() * .12f : .22f + random() * .14f;
    balls[i] = {std::cos(turn) * reach, std::sin(turn) * reach, (outer ? .28f : .36f) + random() * .1f};
  }
  for(int y = 0; y < image_size; ++y)
    for(int x = 0; x < image_size; ++x) {
      const float u = (float(x) + .5f) / (image_size / 2) - 1, v = (float(y) + .5f) / (image_size / 2) - 1;
      float clear = 1;
      for(const auto &ball : balls) {
        const float dx = u - ball.x, dy = v - ball.y, inside = 1 - (dx * dx + dy * dy) / (ball.radius * ball.radius);
        if(inside > 0) clear *= 1 - smooth_step(inside) * .6f;
      }
      const float edge = smooth_step((1 - (u * u + v * v)) * 2.2f);
      image.coverage[y * image_size + x] = uint8_t((1 - clear) * edge * 255 + .5f);
    }
  image.find_ends();
}

// How covered pixels change. Channels are named after where they sit in the pixel.
struct Paint {
  uint8_t high, middle, low;
  uint8_t opacity;
  // Share of what is behind that a covered pixel hides; 255 is ordinary blending, 0 only adds light.
  uint8_t hide;
  // The particle's depth, and the fade where something is close behind it: full strength once
  // (difference >> shift) reaches `reach`.
  uint8_t shift;
  uint16_t depth, reach, slope;
};

// Blends `count` pixels of one row. Hidden pixels get no fade, so they keep their value.
inline void blend_scalar(uint16_t *pixels, const uint16_t *depth, const uint8_t *coverage, int count, const Paint &paint) noexcept {
  using billboard_span_detail::divide;
  for(int i = 0; i < count; ++i) {
    const uint32_t behind = depth[i] & billboard_span_detail::depth_mask;
    if(!coverage[i] || behind >= paint.depth) continue;
    const uint32_t gap = std::min<uint32_t>((paint.depth - behind) >> paint.shift, paint.reach);
    const uint32_t cover = divide<8>(divide<8>(uint32_t(coverage[i]) * paint.opacity) * (gap * paint.slope >> 8));
    const uint32_t keep = 255u - divide<8>(cover * paint.hide), old = pixels[i];
    const uint32_t high = std::min<uint32_t>(divide<8>((old >> 11) * keep + paint.high * cover), 31u);
    const uint32_t middle = std::min<uint32_t>(divide<8>((old >> 5 & 63u) * keep + paint.middle * cover), 63u);
    const uint32_t low = std::min<uint32_t>(divide<8>((old & 31u) * keep + paint.low * cover), 31u);
    pixels[i] = uint16_t(high << 11 | middle << 5 | low);
  }
}

inline void blend_row(uint16_t *pixels, const uint16_t *depth, const uint8_t *coverage, int count, const Paint &paint) noexcept {
#if BLIT3D_PARTICLE_NEON
  using namespace billboard_span_detail;
  const uint16x8_t front = vdupq_n_u16(paint.depth), reach = vdupq_n_u16(paint.reach);
  const int16x8_t shift = vdupq_n_s16(int16_t(-int(paint.shift)));
  const uint8x8_t opacity = vdup_n_u8(paint.opacity), hide = vdup_n_u8(paint.hide);
  const uint8x8_t high = vdup_n_u8(paint.high), middle = vdup_n_u8(paint.middle), low = vdup_n_u8(paint.low);
  for(; count >= 8; count -= 8, pixels += 8, depth += 8, coverage += 8) {
    uint8x8_t cover = vld1_u8(coverage);
    if(!vget_lane_u64(vreinterpret_u64_u8(cover), 0)) continue;
    const uint16x8_t gap = vminq_u16(vshlq_u16(vqsubq_u16(front, vandq_u16(vld1q_u16(depth), vdupq_n_u16(depth_mask))), shift), reach);
    cover = divide8<8>(vmull_u8(divide8<8>(vmull_u8(cover, opacity)), vshrn_n_u16(vmulq_n_u16(gap, paint.slope), 8)));
    if(!vget_lane_u64(vreinterpret_u64_u8(cover), 0)) continue;
    const uint8x8_t keep = vmvn_u8(divide8<8>(vmull_u8(cover, hide)));
    const Channels under = split(vld1q_u16(pixels));
    vst1q_u16(pixels, join({vmin_u8(mix(under.red, keep, high, cover), vdup_n_u8(31)), vmin_u8(mix(under.green, keep, middle, cover), vdup_n_u8(63)),
                            vmin_u8(mix(under.blue, keep, low, cover), vdup_n_u8(31))}));
  }
#endif
  blend_scalar(pixels, depth, coverage, count, paint);
}

// Rows [first_row, first_row + rows) of a picture. Strides count pixels.
struct Target {
  uint16_t *pixels = nullptr;
  size_t pixel_stride = 0;
  // Renderer depth, or warp keys, which are `key_offset` larger.
  const uint16_t *depth = nullptr;
  size_t depth_stride = 0;
  int first_row = 0, rows = 0;
  uint16_t key_offset = 0;
};
// Which end of an RGB565 pixel holds red: the high bits in the renderer's bands, the low bits in SDK surfaces.
enum class RedEnd : uint8_t { High, Low };

// The size of the picture particles are drawn in, and of the part in its middle that is shown. The pixel
// limit counts shown pixels, so a guard band does not change what is drawn.
struct Picture {
  int width = 0, height = 0, shown_width = 0, shown_height = 0;
};

class Painter {
public:
  struct Summary {
    uint16_t drawn = 0, shrunk = 0;
    uint32_t pixels = 0;
  };

  // Allocates. Keeps the larger capacity of this and earlier calls.
  bool reserve(size_t particles) noexcept {
    if(!images_) {
      std::unique_ptr<Images> images(new(std::nothrow) Images);
      if(!images) return false;
      build_soft(images->soft);
      build_puff(images->puff[0], 0x2545f491u);
      build_puff(images->puff[1], 0x9e3779b9u);
      images_ = std::move(images);
    }
    if(particles <= capacity_) return true;
    std::unique_ptr<Sprite[]> sprites(new(std::nothrow) Sprite[particles]);
    std::unique_ptr<Order[]> order(new(std::nothrow) Order[particles]);
    if(!sprites || !order) return false;
    sprites_ = std::move(sprites);
    order_ = std::move(order);
    capacity_ = particles;
    count_ = 0;
    return true;
  }
  size_t capacity() const noexcept { return capacity_; }

  // Places every particle on the picture, farthest first. `fog`, when there is any, makes distant ones
  // fainter. False for a camera that cannot be used.
  bool prepare(const Particle3DValue *particles, size_t particle_count, const Camera3DValue &camera, const Picture &picture, RedEnd red,
               uint32_t pixel_limit, const effects::Fog *fog = nullptr) noexcept {
    count_ = 0;
    summary_ = {};
    if(!particle_count) return true;
    Vec3D forward, right, up;
    if(!camera_basis3d(camera, forward, right, up)) return false;
    constexpr float half_degree = 3.14159265f / 360.0f;
    const float tangent = std::tan(camera.fov_degrees * half_degree), middle_x = float(picture.width) * .5f, middle_y = float(picture.height) * .5f;
    const float aspect = camera.aspect_ratio > 0 ? camera.aspect_ratio : float(picture.width) / float(picture.height);
    const float focal_y = middle_y / tangent, focal_x = middle_x / (tangent * aspect);
    const auto across = [](Vec3D a, Vec3D b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    for(size_t i = 0; i < std::min(particle_count, capacity_); ++i) {
      const auto &particle = particles[i];
      const Vec3D offset = vec3d_subtract(particle.position, camera.position);
      const float distance = across(offset, forward);
      if(distance <= camera.near_plane || distance >= camera.far_plane || !particle.opacity) continue;
      auto &sprite = sprites_[count_];
      const float scale = 1 / distance;
      sprite.distance = distance;
      sprite.x = middle_x + across(offset, right) * scale * focal_x;
      sprite.y = middle_y - across(offset, up) * scale * focal_y;
      sprite.radius_x = particle.radius * scale * focal_x;
      sprite.radius_y = particle.radius * scale * focal_y;
      // Something the camera is about to touch would fill the picture, so it fades away instead.
      const float fade = std::min((distance - camera.near_plane) / (2 * particle.radius + .001f), 1.0f);
      float opacity = float(particle.opacity) * fade;
      // What lies behind a particle is at least as foggy, so fading it is enough.
      if(fog) opacity *= float(256 - effects::fog_amount_at(*fog, camera.near_plane, distance)) * (1.0f / 256);
      sprite.dot = particle.shape == ParticleShape3D::Spark || sprite.radius_y < smallest_image;
      if(sprite.dot) {
        // A dot smaller than a pixel gets dimmer instead of smaller.
        if(sprite.radius_y < .6f) {
          opacity *= sprite.radius_y * (1 / .6f);
          sprite.radius_y = .6f;
        }
        sprite.tail_x = across(particle.streak, right) * scale * focal_x;
        sprite.tail_y = -across(particle.streak, up) * scale * focal_y;
        const float length = std::sqrt(sprite.tail_x * sprite.tail_x + sprite.tail_y * sprite.tail_y);
        if(length > longest_streak) {
          sprite.tail_x *= longest_streak / length;
          sprite.tail_y *= longest_streak / length;
        }
        sprite.radius_x = sprite.radius_y;
      } else sprite.tail_x = sprite.tail_y = 0;
      sprite.paint.opacity = uint8_t(opacity + .5f);
      if(!sprite.paint.opacity || outside(sprite, picture)) continue;
      set_paint(sprite.paint, particle, distance, camera.near_plane, red);
      sprite.hard = particle.shape == ParticleShape3D::Spark;
      sprite.mirror_x = particle.variant & 1 ? image_size - 1 : 0;
      sprite.mirror_y = particle.variant & 2 ? image_size - 1 : 0;
      sprite.image = particle.shape == ParticleShape3D::Puff ? &images_->puff[particle.variant >> 2 & 1] : &images_->soft;
      order_[count_] = {distance, uint16_t(count_)};
      ++count_;
    }
    fit(picture, pixel_limit);
    for(size_t i = 0; i < count_; ++i) place(sprites_[i], picture);
    std::sort(order_.get(), order_.get() + count_, [](const Order &a, const Order &b) {
      return a.distance != b.distance ? a.distance > b.distance : a.sprite < b.sprite;
    });
    summary_.drawn = uint16_t(count_);
    return true;
  }

  size_t size() const noexcept { return count_; }
  const Summary &summary() const noexcept { return summary_; }
  // View distance of the n-th particle from the back.
  float distance(size_t index) const noexcept { return order_[index].distance; }
  // Calls sign(first_row, last_row, value) for each particle from the back. Equal values draw equal pixels.
  template<class Sign> void sign(Sign &&sign) const noexcept {
    for(size_t i = 0; i < count_; ++i) {
      const auto &sprite = sprites_[order_[i].sprite];
      if(sprite.top >= sprite.bottom) continue;
      uint64_t value = 1;
      const auto add = [&value](uint64_t part) {
        value = (value ^ part) * UINT64_C(0x9e3779b97f4a7c15);
        value ^= value >> 32;
      };
      for(const float part : {sprite.distance, sprite.x, sprite.y, sprite.radius_x, sprite.radius_y, sprite.tail_x, sprite.tail_y}) {
        uint32_t bits;
        std::memcpy(&bits, &part, sizeof(bits));
        add(bits);
      }
      const auto &paint = sprite.paint;
      add(uint64_t(paint.high) | uint64_t(paint.middle) << 8 | uint64_t(paint.low) << 16 | uint64_t(paint.opacity) << 24 | uint64_t(paint.hide) << 32 |
          uint64_t(sprite.mirror_x) << 40 | uint64_t(sprite.mirror_y) << 48 | uint64_t(sprite.hard) << 56);
      add(uint64_t(paint.depth) | uint64_t(paint.reach) << 16 | uint64_t(paint.shift) << 32 | uint64_t(image_index(sprite)) << 40);
      sign(sprite.top, sprite.bottom - 1, value);
    }
  }

  // Draws the n-th particle from the back into the rows of `target`.
  void draw(size_t index, const Target &target) const noexcept {
    const auto &sprite = sprites_[order_[index].sprite];
    const int top = std::max(int(sprite.top), target.first_row), bottom = std::min(int(sprite.bottom), target.first_row + target.rows);
    if(top >= bottom) return;
    Paint paint = sprite.paint;
    paint.depth = uint16_t(paint.depth + target.key_offset);
    uint8_t coverage[row_pixels];
    if(sprite.dot) draw_dot(sprite, paint, target, top, bottom, coverage);
    else draw_image(sprite, paint, target, top, bottom, coverage);
  }
  void draw_all(const Target &target) const noexcept {
    for(size_t i = 0; i < count_; ++i) draw(i, target);
  }

private:
  struct Images {
    Image soft, puff[2];
  };
  struct Sprite {
    const Image *image;
    float distance;
    // Centre, radius and tail in pixels.
    float x, y, radius_x, radius_y, tail_x, tail_y;
    // Texel under the first pixel's centre, and texels per pixel, in 1/65536.
    uint32_t u, v, step_u, step_v;
    int16_t left, top, right, bottom;
    Paint paint;
    bool dot, hard;
    uint8_t mirror_x, mirror_y;
  };
  struct Order {
    float distance;
    uint16_t sprite;
  };
  // The widest render frame, rounded up.
  static constexpr int row_pixels = 1024;

  int image_index(const Sprite &sprite) const noexcept { return sprite.image == &images_->soft ? 0 : sprite.image == &images_->puff[0] ? 1 : 2; }

  static bool outside(const Sprite &sprite, const Picture &picture) noexcept {
    const float low_x = std::min(sprite.x, sprite.x + sprite.tail_x) - sprite.radius_x - 1, high_x = std::max(sprite.x, sprite.x + sprite.tail_x) + sprite.radius_x + 1;
    const float low_y = std::min(sprite.y, sprite.y + sprite.tail_y) - sprite.radius_y - 1, high_y = std::max(sprite.y, sprite.y + sprite.tail_y) + sprite.radius_y + 1;
    // Written so that a position that is not finite is outside.
    return !(high_x > 0 && low_x < float(picture.width) && high_y > 0 && low_y < float(picture.height));
  }

  static void set_paint(Paint &paint, const Particle3DValue &particle, float distance, float near_plane, RedEnd red) noexcept {
    const auto level = [](uint8_t value, uint32_t top) { return uint8_t((value * top + 127) / 255); };
    paint.high = level(red == RedEnd::High ? particle.color.r : particle.color.b, 31);
    paint.middle = level(particle.color.g, 63);
    paint.low = level(red == RedEnd::High ? particle.color.b : particle.color.r, 31);
    paint.hide = uint8_t(255 - particle.glow);
    const float scale = depth_numerator * near_plane, depth = scale / distance;
    paint.depth = uint16_t(std::clamp(depth, 1.0f, depth_numerator));
    // The fade ends at a surface one radius behind the centre.
    uint32_t gap = uint32_t(std::clamp(float(paint.depth) - scale / (distance + particle.radius), 1.0f, depth_numerator));
    paint.shift = 0;
    for(; gap > 255; gap >>= 1) ++paint.shift;
    paint.reach = uint16_t(gap);
    // Rounded up, so that `reach` itself gives full strength and the product still fits 16 bits.
    paint.slope = uint16_t((65280 + gap - 1) / gap);
  }

  // Shown pixels a sprite covers when no radius exceeds `largest`. Only an upper limit: corners are empty.
  static float covered(const Sprite &sprite, const Picture &picture, float largest) noexcept {
    const float scale = std::min(largest / sprite.radius_y, 1.0f), rx = sprite.radius_x * scale, ry = sprite.radius_y * scale;
    if(sprite.dot) return (std::sqrt(sprite.tail_x * sprite.tail_x + sprite.tail_y * sprite.tail_y) + 2 * ry + 1) * (2 * ry + 1);
    const float left = float(picture.width - picture.shown_width) * .5f, top = float(picture.height - picture.shown_height) * .5f;
    const float width = std::min(sprite.x + rx, left + float(picture.shown_width)) - std::max(sprite.x - rx, left);
    const float height = std::min(sprite.y + ry, top + float(picture.shown_height)) - std::max(sprite.y - ry, top);
    return width > 0 && height > 0 ? width * height : 0;
  }
  // Keeps the frame within its pixel limit. One largest radius for all sprites means that small ones are
  // never touched, nothing disappears, and a slowly nearing effect shrinks slowly instead of jumping.
  void fit(const Picture &picture, uint32_t pixel_limit) noexcept {
    const float limit = float(pixel_limit ? pixel_limit : uint32_t(picture.shown_width) * uint32_t(picture.shown_height));
    const auto total = [&](float largest) {
      float sum = 0;
      for(size_t i = 0; i < count_; ++i) sum += covered(sprites_[i], picture, largest);
      return sum;
    };
    float high = 0;
    for(size_t i = 0; i < count_; ++i) high = std::max(high, sprites_[i].radius_y);
    float largest = std::min(high, float(picture.shown_height)), pixels = total(largest);
    if(pixels > limit) {
      float low = 1;
      for(int i = 0; i < 10; ++i) {
        const float middle = (low + largest) * .5f;
        (total(middle) > limit ? largest : low) = middle;
      }
      largest = low;
      pixels = total(largest);
    }
    summary_.pixels = uint32_t(pixels);
    for(size_t i = 0; i < count_; ++i) {
      auto &sprite = sprites_[i];
      if(sprite.radius_y <= largest) continue;
      sprite.radius_x *= largest / sprite.radius_y;
      sprite.radius_y = largest;
      ++summary_.shrunk;
    }
  }

  // The pixels whose centres lie inside, and where they sample the image.
  static void place(Sprite &sprite, const Picture &picture) noexcept {
    if(sprite.dot) {
      const float reach = sprite.radius_y + .5f;
      const float low = std::min(sprite.y, sprite.y + sprite.tail_y) - reach, high = std::max(sprite.y, sprite.y + sprite.tail_y) + reach;
      sprite.left = 0;
      sprite.right = int16_t(picture.width);
      sprite.top = int16_t(std::ceil(std::clamp(low - .5f, 0.0f, float(picture.height))));
      sprite.bottom = int16_t(std::ceil(std::clamp(high - .5f, 0.0f, float(picture.height))));
      return;
    }
    const auto axis = [](float center, float radius, int size, int16_t &from, int16_t &to, uint32_t &at, uint32_t &step) {
      const float start = center - radius;
      from = int16_t(std::ceil(std::clamp(start - .5f, 0.0f, float(size))));
      to = int16_t(std::ceil(std::clamp(center + radius - .5f, 0.0f, float(size))));
      const float texels = image_size * 65536.0f / (2 * radius);
      step = uint32_t(texels);
      at = uint32_t(std::max((float(from) + .5f - start) * texels, 0.0f));
    };
    axis(sprite.x, sprite.radius_x, picture.width, sprite.left, sprite.right, sprite.u, sprite.step_u);
    axis(sprite.y, sprite.radius_y, picture.height, sprite.top, sprite.bottom, sprite.v, sprite.step_v);
  }

  static void blend(const Target &target, int row, int x, int count, const uint8_t *coverage, const Paint &paint) noexcept {
    const size_t line = size_t(row - target.first_row);
    blend_row(target.pixels + line * target.pixel_stride + x, target.depth + line * target.depth_stride + x, coverage, count, paint);
  }

  static void draw_image(const Sprite &sprite, const Paint &paint, const Target &target, int top, int bottom, uint8_t *coverage) noexcept {
    int drawn_line = -1, from = 0, to = 0;
    uint32_t v = sprite.v + uint32_t(top - sprite.top) * sprite.step_v;
    for(int row = top; row < bottom; ++row, v += sprite.step_v) {
      const int line = int(std::min<uint32_t>(v >> 16, image_size - 1)) ^ sprite.mirror_y;
      // A large particle uses each line of its image for several rows.
      if(line != drawn_line) {
        drawn_line = line;
        int first = sprite.image->first[line], last = sprite.image->last[line];
        if(sprite.mirror_x) {
          const int other = image_size - 1 - last;
          last = image_size - 1 - first;
          first = other;
        }
        from = to = sprite.left;
        if(first > last) continue;
        // The pixels whose texel lies in [first, last].
        const auto pixels_before = [&](uint32_t texel) {
          const uint32_t edge = texel << 16;
          return edge > sprite.u ? int((edge - sprite.u + sprite.step_u - 1) / sprite.step_u) : 0;
        };
        from = std::min(sprite.left + pixels_before(uint32_t(first)), int(sprite.right));
        to = std::min(sprite.left + pixels_before(uint32_t(last) + 1), int(sprite.right));
        const uint8_t *texels = sprite.image->coverage + line * image_size;
        uint32_t u = sprite.u + uint32_t(from - sprite.left) * sprite.step_u;
        for(int x = 0; x < to - from; ++x, u += sprite.step_u) coverage[x] = texels[(u >> 16) ^ sprite.mirror_x];
      }
      if(from < to) blend(target, row, from, to - from, coverage, paint);
    }
  }

  // A dot is every point near the line from its centre to the end of its tail.
  static void draw_dot(const Sprite &sprite, const Paint &paint, const Target &target, int top, int bottom, uint8_t *coverage) noexcept {
    const float outer = sprite.radius_y + .5f, inner = sprite.hard ? std::max(sprite.radius_y - .5f, 0.0f) : 0;
    const float fall = 1 / (outer * outer - inner * inner), edge = outer * outer;
    const float length = sprite.tail_x * sprite.tail_x + sprite.tail_y * sprite.tail_y, per_length = length > .01f ? 1 / length : 0;
    for(int row = top; row < bottom; ++row) {
      const float y = float(row) + .5f - sprite.y;
      // The part of the line this row can reach.
      float start = 0, end = 1;
      if(std::fabs(sprite.tail_y) > .01f) {
        const float a = (y - outer) / sprite.tail_y, b = (y + outer) / sprite.tail_y;
        start = std::clamp(std::min(a, b), 0.0f, 1.0f);
        end = std::clamp(std::max(a, b), 0.0f, 1.0f);
      }
      const float x_a = sprite.x + sprite.tail_x * start, x_b = sprite.x + sprite.tail_x * end;
      const int from = int(std::ceil(std::clamp(std::min(x_a, x_b) - outer - .5f, 0.0f, float(sprite.right))));
      const int to = int(std::ceil(std::clamp(std::max(x_a, x_b) + outer - .5f, 0.0f, float(sprite.right))));
      if(from >= to) continue;
      for(int i = from; i < to; ++i) {
        const float x = float(i) + .5f - sprite.x;
        const float along = std::clamp((x * sprite.tail_x + y * sprite.tail_y) * per_length, 0.0f, 1.0f);
        const float dx = x - sprite.tail_x * along, dy = y - sprite.tail_y * along;
        const float share = std::clamp((edge - (dx * dx + dy * dy)) * fall, 0.0f, 1.0f);
        // The tail gets weaker towards its end.
        coverage[i - from] = uint8_t(share * (1 - along * .85f) * 255 + .5f);
      }
      blend(target, row, from, to - from, coverage, paint);
    }
  }

  std::unique_ptr<Images> images_;
  std::unique_ptr<Sprite[]> sprites_;
  std::unique_ptr<Order[]> order_;
  size_t capacity_ = 0, count_ = 0;
  Summary summary_;
};

}

#undef BLIT3D_PARTICLE_NEON
