#pragma once

#include "../three_d.hpp"
#include "../vec3d_math.hpp"
#include "effect_face.hpp"
#include "fog.hpp"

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
// Pictures and meshes need those, and are drawn as the faces of effect_face.hpp.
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
    uint16_t drawn = 0, shrunk = 0, groups = 0;
    // The part of `pixels` that pictures and meshes cover.
    uint32_t image_pixels = 0;
    uint32_t pixels = 0;
  };

  // Allocates. Keeps the larger capacities of this and earlier calls.
  bool reserve(size_t particles, size_t images = 0, size_t meshes = 0, size_t triangles = 0) noexcept {
    const size_t groups = std::max(images + meshes, group_capacity_), faces = std::max(images + triangles, face_capacity_);
    if(!images_) {
      std::unique_ptr<Images> images(new(std::nothrow) Images);
      if(!images) return false;
      build_soft(images->soft);
      build_puff(images->puff[0], 0x2545f491u);
      build_puff(images->puff[1], 0x9e3779b9u);
      images_ = std::move(images);
    }
    particles = std::max(particles, capacity_);
    if(particles == capacity_ && groups == group_capacity_ && faces == face_capacity_) return true;
    std::unique_ptr<Sprite[]> sprites(new(std::nothrow) Sprite[particles]);
    std::unique_ptr<Order[]> order(new(std::nothrow) Order[particles + groups]);
    std::unique_ptr<Group[]> new_groups(groups ? new(std::nothrow) Group[groups] : nullptr);
    std::unique_ptr<Face[]> new_faces(faces ? new(std::nothrow) Face[faces] : nullptr);
    if(!sprites || !order || (groups && !new_groups) || (faces && !new_faces)) return false;
    sprites_ = std::move(sprites);
    order_ = std::move(order);
    groups_ = std::move(new_groups);
    faces_ = std::move(new_faces);
    capacity_ = particles;
    group_capacity_ = groups;
    face_capacity_ = faces;
    count_ = order_count_ = first_held_ = 0;
    return true;
  }
  size_t capacity() const noexcept { return capacity_; }

  // Places everything on the picture, farthest first. `fog`, when there is any, makes distant things
  // fainter. What does not fit the reserved room is left out. False for a camera that cannot be used. A flat
  // camera needs `flat`, the depths its renderer stores.
  bool prepare(const ParticleList3D &list, const Camera3DValue &camera, const Picture &picture, RedEnd red, uint32_t pixel_limit,
               const effects::Fog *fog = nullptr, const FlatDepths *flat = nullptr) noexcept {
    count_ = order_count_ = first_held_ = 0;
    held_top_ = held_bottom_ = 0;
    summary_ = {};
    if(list.empty()) return true;
    const Particle3DValue *particles = list.particles;
    Vec3D forward, right, up;
    if(!camera_basis3d(camera, forward, right, up) || (camera.projection == Projection3D::Flat) != (flat != nullptr)) return false;
    constexpr float half_degree = 3.14159265f / 360.0f;
    // Of a flat camera: half its height in metres.
    const float tangent = flat ? camera.view_height * .5f : std::tan(camera.fov_degrees * half_degree), middle_x = float(picture.width) * .5f, middle_y = float(picture.height) * .5f;
    const float aspect = camera.aspect_ratio > 0 ? camera.aspect_ratio : float(picture.width) / float(picture.height);
    const float focal_y = middle_y / tangent, focal_x = middle_x / (tangent * aspect);
    const auto across = [](Vec3D a, Vec3D b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
    FaceView view{camera.position, forward, right, up, middle_x, middle_y, focal_x, focal_y, camera.near_plane, camera.far_plane, picture.width,
                  picture.height, float(picture.width - picture.shown_width) * .5f, float(picture.height - picture.shown_height) * .5f, 0, 0};
    view.shown_right = view.shown_left + float(picture.shown_width);
    view.shown_bottom = view.shown_top + float(picture.shown_height);
    // What a lens of 60 degrees sees from there is as tall.
    constexpr float lens = .8660254f;
    view.flat = flat;
    view.lens = camera.view_height * lens * float(picture.shown_height) / float(picture.height);
    for(size_t i = 0; i < std::min(list.particle_count, capacity_); ++i) {
      const auto &particle = particles[i];
      const Vec3D offset = vec3d_subtract(particle.position, camera.position);
      const float distance = across(offset, forward);
      if(distance <= camera.near_plane || distance >= camera.far_plane || !particle.opacity) continue;
      auto &sprite = sprites_[count_];
      const float scale = flat ? 1 : 1 / distance;
      sprite.distance = distance;
      sprite.x = middle_x + across(offset, right) * scale * focal_x;
      sprite.y = middle_y - across(offset, up) * scale * focal_y;
      sprite.radius_x = particle.radius * scale * focal_x;
      sprite.radius_y = particle.radius * scale * focal_y;
      // Something the camera is about to touch would fill the picture, so it fades away instead.
      const float fade = std::min((distance - camera.near_plane) / (2 * particle.radius + .001f), 1.0f);
      float opacity = float(particle.opacity) * fade;
      // What lies behind a particle is at least as foggy, so fading it is enough.
      if(fog) opacity *= float(256 - fog_at(*fog, view, distance)) * (1.0f / 256);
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
      set_paint(sprite.paint, particle, distance, view, red);
      sprite.hard = particle.shape == ParticleShape3D::Spark;
      sprite.mirror_x = particle.variant & 1 ? image_size - 1 : 0;
      sprite.mirror_y = particle.variant & 2 ? image_size - 1 : 0;
      sprite.image = particle.shape == ParticleShape3D::Puff ? &images_->puff[particle.variant >> 2 & 1] : &images_->soft;
      order_[count_] = {view.nearer(distance, particle.closer), uint16_t(count_), particle.held_in_front && !flat};
      ++count_;
    }
    order_count_ = count_;
    place_groups(list, view, picture, red, pixel_limit ? pixel_limit : uint32_t(picture.shown_width) * uint32_t(picture.shown_height), fog);
    for(size_t i = 0; i < count_; ++i) place(sprites_[i], picture);
    std::sort(order_.get(), order_.get() + order_count_, [](const Order &a, const Order &b) {
      if(a.held != b.held) return b.held;
      return a.distance != b.distance ? a.distance > b.distance : a.sprite < b.sprite;
    });
    find_held();
    summary_.drawn = uint16_t(count_);
    return true;
  }

  size_t size() const noexcept { return order_count_; }
  // Things held in front of the camera come after all others, farthest first again, and lie in these rows.
  size_t first_held() const noexcept { return first_held_; }
  int held_top() const noexcept { return held_top_; }
  int held_bottom() const noexcept { return held_bottom_; }
  const Summary &summary() const noexcept { return summary_; }
  // View distance of the n-th thing from the back.
  float distance(size_t index) const noexcept { return order_[index].distance; }
  // Calls sign(first_row, last_row, value) for each of them from the back. Equal values draw equal pixels.
  template<class Sign> void sign(Sign &&sign) const noexcept {
    for(size_t i = 0; i < order_count_; ++i) {
      uint64_t value = order_[i].held ? 3 : 1;
      const auto add = [&value](uint64_t part) {
        value = (value ^ part) * UINT64_C(0x9e3779b97f4a7c15);
        value ^= value >> 32;
      };
      const auto add_float = [&add](float part) {
        uint32_t bits;
        std::memcpy(&bits, &part, sizeof(bits));
        add(bits);
      };
      if(order_[i].sprite >= first_group) {
        const auto &group = groups_[order_[i].sprite - first_group];
        for(uint32_t n = group.first; n < group.first + group.count; ++n) {
          const auto &face = faces_[n];
          const auto &surface = face.surface;
          value = order_[i].held ? 3 : 1;
          add_float(group.distance);
          for(const float part : {face.q, face.u, face.v, face.depth, face.depth_dy, face.origin_y, surface.x_origin, surface.q_dx, surface.q_dy,
                                  surface.u_dx, surface.u_dy, surface.v_dx, surface.v_dy, surface.depth_dx}) add_float(part);
          for(int corner = 0; corner < face.corners; ++corner) {
            add_float(face.x[corner]);
            add_float(face.y[corner]);
          }
          add(uint64_t(reinterpret_cast<uintptr_t>(surface.pixels)));
          add(uint64_t(surface.red) | uint64_t(surface.green) << 8 | uint64_t(surface.blue) << 16 | uint64_t(surface.opacity) << 24 | uint64_t(surface.hide) << 32);
          add(uint64_t(surface.min_u) | uint64_t(surface.min_v) << 16 | uint64_t(surface.max_u) << 32 | uint64_t(surface.max_v) << 48);
          sign(face.top, face.bottom - 1, value);
        }
        continue;
      }
      const auto &sprite = sprites_[order_[i].sprite];
      if(sprite.top >= sprite.bottom) continue;
      for(const float part : {sprite.distance, sprite.x, sprite.y, sprite.radius_x, sprite.radius_y, sprite.tail_x, sprite.tail_y}) add_float(part);
      const auto &paint = sprite.paint;
      add(uint64_t(paint.high) | uint64_t(paint.middle) << 8 | uint64_t(paint.low) << 16 | uint64_t(paint.opacity) << 24 | uint64_t(paint.hide) << 32 |
          uint64_t(sprite.mirror_x) << 40 | uint64_t(sprite.mirror_y) << 48 | uint64_t(sprite.hard) << 56);
      add(uint64_t(paint.depth) | uint64_t(paint.reach) << 16 | uint64_t(paint.shift) << 32 | uint64_t(image_index(sprite)) << 40);
      sign(sprite.top, sprite.bottom - 1, value);
    }
  }

  // Draws the n-th thing from the back into the rows of `target`.
  void draw(size_t index, const Target &target) const noexcept {
    if(order_[index].sprite >= first_group) {
      const auto &group = groups_[order_[index].sprite - first_group];
      for(uint32_t i = group.first; i < group.first + group.count; ++i)
        draw_face(faces_[i], target.pixels, target.pixel_stride, target.depth, target.depth_stride, target.first_row, target.first_row,
                  target.first_row + target.rows, picture_width_, target.key_offset);
      return;
    }
    const auto &sprite = sprites_[order_[index].sprite];
    const int top = std::max(int(sprite.top), target.first_row), bottom = std::min(int(sprite.bottom), target.first_row + target.rows);
    if(top >= bottom) return;
    Paint paint = sprite.paint;
    paint.depth = uint16_t(paint.depth + target.key_offset);
    uint8_t coverage[row_pixels];
    if(sprite.dot) draw_dot(sprite, paint, target, top, bottom, coverage);
    else draw_image(sprite, paint, target, top, bottom, coverage);
  }
  void draw_all(const Target &target, size_t first, size_t end) const noexcept {
    for(size_t i = first; i < end; ++i) draw(i, target);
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
    // An index into sprites_, or first_group and up for groups_.
    uint16_t sprite;
    bool held;
  };
  // One picture or mesh.
  struct Group {
    uint32_t first, count;
    float distance;
    // Centre and reach in pixels of a picture that faces the camera and may be drawn smaller.
    float x, y, radius_x, radius_y;
    // How much longer a stretched picture is.
    float tail;
    uint16_t image;
    bool shrinks, held;
    float closer;
  };
  static constexpr uint16_t first_group = most_particles;
  // The widest render frame, rounded up.
  static constexpr int row_pixels = 1024;

  void find_held() noexcept {
    first_held_ = order_count_;
    held_top_ = held_bottom_ = 0;
    const auto add = [this](int top, int bottom) {
      if(top >= bottom) return;
      held_top_ = held_top_ < held_bottom_ ? std::min(held_top_, top) : top;
      held_bottom_ = std::max(held_bottom_, bottom);
    };
    while(first_held_ && order_[first_held_ - 1].held) {
      const auto &at = order_[--first_held_];
      if(at.sprite < first_group) add(sprites_[at.sprite].top, sprites_[at.sprite].bottom);
      else {
        const auto &group = groups_[at.sprite - first_group];
        for(uint32_t i = group.first; i < group.first + group.count; ++i) add(faces_[i].top, faces_[i].bottom);
      }
    }
  }
  int image_index(const Sprite &sprite) const noexcept { return sprite.image == &images_->soft ? 0 : sprite.image == &images_->puff[0] ? 1 : 2; }

  static bool outside(const Sprite &sprite, const Picture &picture) noexcept {
    const float low_x = std::min(sprite.x, sprite.x + sprite.tail_x) - sprite.radius_x - 1, high_x = std::max(sprite.x, sprite.x + sprite.tail_x) + sprite.radius_x + 1;
    const float low_y = std::min(sprite.y, sprite.y + sprite.tail_y) - sprite.radius_y - 1, high_y = std::max(sprite.y, sprite.y + sprite.tail_y) + sprite.radius_y + 1;
    // Written so that a position that is not finite is outside.
    return !(high_x > 0 && low_x < float(picture.width) && high_y > 0 && low_y < float(picture.height));
  }

  // 0 to 256.
  static uint32_t fog_at(const effects::Fog &fog, const FaceView &view, float distance) noexcept {
    return view.flat ? effects::fog_amount(fog, uint16_t(std::clamp(view.flat->stored(distance), 0.0f, depth_numerator)))
                     : effects::fog_amount_at(fog, view.near_plane, distance);
  }

  static void set_paint(Paint &paint, const Particle3DValue &particle, float distance, const FaceView &view, RedEnd red) noexcept {
    const auto level = [](uint8_t value, uint32_t top) { return uint8_t((value * top + 127) / 255); };
    paint.high = level(red == RedEnd::High ? particle.color.r : particle.color.b, 31);
    paint.middle = level(particle.color.g, 63);
    paint.low = level(red == RedEnd::High ? particle.color.b : particle.color.r, 31);
    paint.hide = uint8_t(255 - particle.glow);
    const float scale = depth_numerator * view.near_plane * particle.closer;
    const float depth = view.flat ? view.flat->stored(view.nearer(distance, particle.closer)) : scale / distance;
    paint.depth = uint16_t(std::clamp(depth, 1.0f, depth_numerator));
    // The fade ends at a surface one radius behind the centre.
    uint32_t gap = uint32_t(std::clamp(view.flat ? -view.flat->step * particle.radius : float(paint.depth) - scale / (distance + particle.radius), 1.0f, depth_numerator));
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
    return covered(sprite.x, sprite.y, rx, ry, picture);
  }
  static float covered(float x, float y, float rx, float ry, const Picture &picture) noexcept {
    const float left = float(picture.width - picture.shown_width) * .5f, top = float(picture.height - picture.shown_height) * .5f;
    const float width = std::min(x + rx, left + float(picture.shown_width)) - std::max(x - rx, left);
    const float height = std::min(y + ry, top + float(picture.shown_height)) - std::max(y - ry, top);
    return width > 0 && height > 0 ? width * height : 0;
  }
  // Keeps the frame within its pixel limit. One largest radius for all sprites means that small ones are
  // never touched, nothing disappears, and a slowly nearing effect shrinks slowly instead of jumping.
  // Returns that radius.
  float fit(const Picture &picture, float limit, size_t group_count) noexcept {
    const auto total = [&](float largest) {
      float sum = 0;
      for(size_t i = 0; i < count_; ++i) sum += covered(sprites_[i], picture, largest);
      for(size_t i = 0; i < group_count; ++i) {
        const auto &group = groups_[i];
        if(!group.shrinks) continue;
        const float scale = std::min(largest / group.radius_y, 1.0f);
        sum += covered(group.x, group.y, group.radius_x * scale, group.radius_y * scale, picture) + 2 * group.radius_x * group.tail * scale * scale;
      }
      return sum;
    };
    float high = 0;
    for(size_t i = 0; i < count_; ++i) high = std::max(high, sprites_[i].radius_y);
    for(size_t i = 0; i < group_count; ++i) if(groups_[i].shrinks) high = std::max(high, groups_[i].radius_y);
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
    summary_.pixels += uint32_t(pixels);
    for(size_t i = 0; i < count_; ++i) pixels -= covered(sprites_[i], picture, largest);
    summary_.image_pixels += uint32_t(std::max(pixels, 0.0f));
    for(size_t i = 0; i < count_; ++i) {
      auto &sprite = sprites_[i];
      if(sprite.radius_y <= largest) continue;
      sprite.radius_x *= largest / sprite.radius_y;
      sprite.radius_y = largest;
      ++summary_.shrunk;
    }
    return largest;
  }

  static Vec3D along(Vec3D from, Vec3D a, float by_a, Vec3D b, float by_b) noexcept {
    return {from.x + a.x * by_a + b.x * by_b, from.y + a.y * by_a + b.y * by_b, from.z + a.z * by_a + b.z * by_b};
  }
  static FacePaint face_paint(const Texture3DView &texture, Color3D color, uint8_t glow, float opacity, float closer, RedEnd red) noexcept {
    const auto level = [](uint8_t value, uint32_t top) { return uint8_t((value * top + 127) / 255); };
    FacePaint paint{};
    paint.picture = texture;
    paint.max_u = texture.width - 1;
    paint.max_v = texture.height - 1;
    // The pictures are SDK pixels, which have red in the low bits.
    paint.swapped = red == RedEnd::High;
    paint.high = level(paint.swapped ? color.r : color.b, 31);
    paint.middle = level(color.g, 63);
    paint.low = level(paint.swapped ? color.b : color.r, 31);
    paint.opacity = uint8_t(opacity + .5f);
    paint.hide = uint8_t(255 - glow);
    paint.closer = closer;
    return paint;
  }
  // Two directions of length 1 that a picture's width and height follow. False when it shows no side.
  static bool stand(const ParticleImage3DValue &image, const FaceView &view, Vec3D &across, Vec3D &upward) noexcept {
    across = view.right;
    upward = view.up;
    Vec3D axis = image.axis;
    const bool still = image.facing == ParticleFacing3D::Flat;
    if(image.facing != ParticleFacing3D::Camera) {
      if(!vec3d_normalize(axis)) return image.facing == ParticleFacing3D::Stretch;
      if(still) {
        across = along(image.right, axis, -float(vec3d_dot(image.right, axis)), {}, 0);
        if(!vec3d_normalize(across)) {
          across = vec3d_cross(std::fabs(axis.y) < .9f ? Vec3D{0, 1, 0} : Vec3D{1, 0, 0}, axis);
          vec3d_normalize(across);
        }
        upward = vec3d_cross(axis, across);
      } else {
        across = vec3d_cross(axis, view.toward_eye(image.position));
        upward = axis;
        if(!vec3d_normalize(across)) {
          // Flying straight at the eye it is a dot.
          across = view.right;
          upward = view.up;
          return image.facing == ParticleFacing3D::Stretch;
        }
        return true;
      }
    }
    if(image.turn != 0) {
      const float angle = image.turn * (3.14159265f / 180), c = std::cos(angle), s = std::sin(angle);
      const Vec3D flat = across;
      across = along({}, flat, c, upward, s);
      upward = along({}, upward, c, flat, -s);
    }
    return true;
  }
  // Adds one image's face, drawn at `scale` of its size. Returns its shown pixels.
  float add_image(Group &group, const ParticleImage3DValue &image, const FaceView &view, RedEnd red, float opacity, float scale) noexcept {
    group.first = uint32_t(face_count_);
    group.count = 0;
    Vec3D across, upward;
    if(!stand(image, view, across, upward)) return 0;
    Vec3D center = image.position;
    float half_height = image.half_height;
    if(image.facing == ParticleFacing3D::Stretch) {
      const float half_length = std::sqrt(image.axis.x * image.axis.x + image.axis.y * image.axis.y + image.axis.z * image.axis.z) * .5f;
      const Vec3D toward = along({}, across, 0, upward, 1);
      const float seen = std::fabs(float(vec3d_dot(toward, image.axis)));
      // A dot that flies at the eye keeps its height.
      if(seen > half_length) half_height += half_length;
      center = along(center, image.axis, -.5f, {}, 0);
    }
    auto paint = face_paint(image.picture, image.color, image.glow, opacity, image.closer, red);
    const int width = image.source_width ? image.source_width : image.picture.width, height = image.source_height ? image.source_height : image.picture.height;
    paint.min_u = image.source_x;
    paint.min_v = image.source_y;
    paint.max_u = image.source_x + width - 1;
    paint.max_v = image.source_y + height - 1;
    paint.wrap = image.scroll_u != 0 || image.scroll_v != 0;
    const float left = float(image.source_x) + image.scroll_u * float(width), top = float(image.source_y) + image.scroll_v * float(height);
    const float half_width = image.half_width * scale;
    half_height *= scale;
    const Vec3D bottom_left = along(center, across, -half_width, upward, -half_height);
    const FaceCorner corners[3] = {{view.see(bottom_left), left, top + float(height)},
                                   {view.see(along(bottom_left, across, 2 * half_width, {}, 0)), left + float(width), top + float(height)},
                                   {view.see(along(bottom_left, upward, 2 * half_height, {}, 0)), left, top}};
    if(face_count_ == face_capacity_ || !build_face(faces_[face_count_], view, paint, corners, true)) return 0;
    group.count = 1;
    return shown_area(faces_[face_count_++], view);
  }
  // Back faces first: in a closed shape they are behind the front ones.
  float add_mesh(Group &group, const ParticleMesh3DValue &mesh, const FaceView &view, RedEnd red, float opacity) noexcept {
    static constexpr uint16_t white = 0xffff;
    auto paint = face_paint(mesh.picture.pixels ? mesh.picture : Texture3DView{&white, 1, 1, nullptr}, mesh.color, mesh.glow, opacity, mesh.closer, red);
    paint.wrap = true;
    group.first = uint32_t(face_count_);
    group.count = 0;
    const auto &m = mesh.pose.m;
    const float width = float(paint.max_u + 1), height = float(paint.max_v + 1);
    const auto corner = [&](uint32_t index) {
      const auto &vertex = mesh.vertices[index];
      const auto &p = vertex.position;
      return FaceCorner{view.see({m[0] * p.x + m[1] * p.y + m[2] * p.z + m[3], m[4] * p.x + m[5] * p.y + m[6] * p.z + m[7],
                                  m[8] * p.x + m[9] * p.y + m[10] * p.z + m[11]}),
                        (vertex.u + mesh.scroll_u) * width, (vertex.v + mesh.scroll_v) * height};
    };
    const size_t triangles = mesh.index_count / 3;
    if(triangles > face_capacity_ - face_count_) return 0;
    float pixels = 0;
    // Front faces collect at the end of the mesh's room and then move up behind the others.
    const size_t room_end = face_count_ + triangles;
    size_t front = room_end;
    for(size_t i = 0; i < triangles; ++i) {
      const uint32_t *index = mesh.indices + i * 3;
      const FaceCorner corners[3] = {corner(index[0]), corner(index[1]), corner(index[2])};
      const Vec3D out = vec3d_cross(vec3d_subtract(corners[1].at, corners[0].at), vec3d_subtract(corners[2].at, corners[0].at));
      // Camera space is mirrored: its third axis points away from the eye.
      const bool faces_eye = view.flat ? out.z > 0 : out.x * corners[0].at.x + out.y * corners[0].at.y + out.z * corners[0].at.z > 0;
      auto &face = faces_[faces_eye ? front - 1 : face_count_];
      if(!build_face(face, view, paint, corners, false)) continue;
      pixels += shown_area(face, view);
      faces_eye ? --front : ++face_count_;
    }
    if(front != face_count_) std::copy(faces_.get() + front, faces_.get() + room_end, faces_.get() + face_count_);
    face_count_ += room_end - front;
    group.count = uint32_t(face_count_ - group.first);
    return pixels;
  }
  // Pictures that lie still and meshes keep their size, because they would look wrong without it. They take
  // their pixels first, but leave a quarter of the limit to everything that can shrink.
  void place_groups(const ParticleList3D &list, const FaceView &view, const Picture &picture, RedEnd red, uint32_t pixel_limit,
                    const effects::Fog *fog) noexcept {
    picture_width_ = picture.width;
    size_t group_count = 0;
    face_count_ = 0;
    float fixed = 0;
    const auto hazy = [&](float opacity, float distance) {
      return fog ? opacity * float(256 - fog_at(*fog, view, std::max(distance, view.near_plane))) * (1.0f / 256) : opacity;
    };
    for(size_t i = 0; i < list.image_count && group_count < group_capacity_; ++i) {
      const auto &image = list.images[i];
      const Vec3D at = view.see(image.position);
      auto &group = groups_[group_count];
      group.distance = at.z;
      group.image = uint16_t(i);
      group.closer = image.closer;
      group.held = image.held_in_front && !view.flat;
      group.shrinks = image.facing != ParticleFacing3D::Flat;
      if(group.shrinks) {
        const float reach = std::max(image.half_width, image.half_height);
        if(at.z <= view.near_plane || at.z >= view.far_plane || !(reach > 0)) continue;
        group.x = view.middle_x + view.aside(at.x, at.z) * view.focal_x;
        group.y = view.middle_y - view.aside(at.y, at.z) * view.focal_y;
        group.radius_x = view.aside(image.facing == ParticleFacing3D::Upright ? image.half_width : reach, at.z) * view.focal_x;
        group.radius_y = view.aside(reach, at.z) * view.focal_y;
        group.tail = 0;
        if(image.facing == ParticleFacing3D::Stretch) {
          const Vec3D end = view.see(along(image.position, image.axis, -1, {}, 0));
          const float depth = std::max(end.z, view.near_plane), x = view.middle_x + view.aside(end.x, depth) * view.focal_x - group.x,
                      y = view.middle_y - view.aside(end.y, depth) * view.focal_y - group.y;
          group.tail = std::sqrt(x * x + y * y);
        }
      } else {
        const float opacity = hazy(float(image.opacity), at.z);
        if(opacity < .5f) continue;
        fixed += add_image(group, image, view, red, opacity, 1);
        if(!group.count) continue;
      }
      ++group_count;
    }
    for(size_t i = 0; i < list.mesh_count && group_count < group_capacity_; ++i) {
      const auto &mesh = list.meshes[i];
      auto &group = groups_[group_count];
      group.distance = view.see({mesh.pose.m[3], mesh.pose.m[7], mesh.pose.m[11]}).z;
      group.shrinks = false;
      group.closer = mesh.closer;
      group.held = mesh.held_in_front && !view.flat;
      const float opacity = hazy(float(mesh.opacity), group.distance);
      if(opacity < .5f) continue;
      fixed += add_mesh(group, mesh, view, red, opacity);
      if(group.count) ++group_count;
    }
    summary_.pixels = summary_.image_pixels = uint32_t(fixed);
    const float largest = fit(picture, std::max(float(pixel_limit) - fixed, float(pixel_limit) * .25f), group_count);
    for(size_t i = 0; i < group_count; ++i) {
      auto &group = groups_[i];
      if(group.shrinks) {
        const auto &image = list.images[group.image];
        // Like a particle, one the camera is about to touch fades away.
        const float reach = std::max(image.half_width, image.half_height), fade = std::min((group.distance - view.near_plane) / (2 * reach + .001f), 1.0f);
        const float opacity = hazy(float(image.opacity) * fade, group.distance), scale = std::min(largest / group.radius_y, 1.0f);
        group.count = 0;
        if(opacity >= .5f) add_image(group, image, view, red, opacity, scale);
        summary_.shrunk = uint16_t(summary_.shrunk + (scale < 1));
      }
      if(!group.count) continue;
      order_[order_count_++] = {view.nearer(group.distance, group.closer), uint16_t(first_group + i), group.held};
      ++summary_.groups;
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
  std::unique_ptr<Group[]> groups_;
  std::unique_ptr<Face[]> faces_;
  size_t capacity_ = 0, count_ = 0, order_count_ = 0, first_held_ = 0, group_capacity_ = 0, face_capacity_ = 0, face_count_ = 0;
  int picture_width_ = 0, held_top_ = 0, held_bottom_ = 0;
  Summary summary_;
};

}

#undef BLIT3D_PARTICLE_NEON
