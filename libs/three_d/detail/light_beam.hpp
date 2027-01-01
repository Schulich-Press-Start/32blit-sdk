#pragma once

#include "../affine_3d.hpp"
#include "effect_view.hpp"

namespace sdk::effects {

// A soft shaft of light as one alpha billboard that turns about its own axis toward the eye. The
// billboard uses mode Fixed, pivot_x 0.5, pivot_y 1, the beam's widest width and its length.

inline constexpr int beam_image_width = 32, beam_image_height = 64;

struct BeamPose {
  Affine3D pose{};
  // Multiplies the beam's strength; 0 means there is nothing to draw and `pose` is not set.
  float opacity = 0;
};

// The beam starts at the origin of `world` and shines along its -y axis for `length` of its own units.
inline BeamPose beam_pose(const Affine3D &world, Vec3D eye, float length, float widest) noexcept {
  const auto &m = world.m;
  BeamPose result;
  const Vec3D top{m[3], m[7], m[11]}, along{m[1], m[5], m[9]};
  const float scale = effects::length(along);
  if(!(scale > 1e-6f) || !std::isfinite(scale) || !(length > 0) || !(widest > 0)) return result;
  const Vec3D up{along.x / scale, along.y / scale, along.z / scale};
  const Vec3D to_eye{eye.x - top.x, eye.y - top.y, eye.z - top.z};
  const float height = float(vec3d_dot(to_eye, up)), distance = effects::length(to_eye);
  Vec3D right = vec3d_cross(up, to_eye);
  const float off_axis = effects::length(right);
  // Straight along the axis there is no side to show.
  const float side = distance > 0 ? smooth(0.1f, 0.4f, off_axis / distance) : 0;
  const float past = std::max({height, -height - length * scale, 0.0f});
  const float outside = std::sqrt(off_axis * off_axis + past * past) - widest * scale * 0.25f;
  result.opacity = side * smooth(0, 0.5f, outside);
  if(!(result.opacity > 0)) return BeamPose{};
  right = {right.x / off_axis, right.y / off_axis, right.z / off_axis};
  const Vec3D facing = vec3d_cross(right, up);
  result.pose.m = {right.x * scale, up.x * scale, facing.x * scale, top.x, right.y * scale, up.y * scale,
                   facing.y * scale, top.y,       right.z * scale,  up.z * scale, facing.z * scale, top.z};
  return result;
}

// Coverage of the beam, top row at the lamp, for a white texture tinted by the billboard's colour. Call
// while loading or when a width changes; `alpha` has beam_image_width * beam_image_height entries.
inline void build_beam_image(float start_width, float end_width, uint8_t *alpha) noexcept {
  const float widest = std::max({start_width, end_width, 1e-6f});
  const float start = std::max(start_width, 0.0f) / widest, end = std::max(end_width, 0.0f) / widest;
  for(int y = 0; y < beam_image_height; ++y) {
    const float down = (float(y) + 0.5f) / float(beam_image_height);
    // Never thinner than about one texel, or a narrow lamp would break into dots.
    const float half = std::max(start + (end - start) * down, 2.2f / float(beam_image_width));
    // The same light spread over a wider beam is weaker, and dust swallows the rest of it.
    const float along = smooth(0, 0.15f, down) * (1.0f - smooth(0.3f, 1.0f, down)) * (0.45f + 0.55f * std::min(start / half, 1.0f));
    for(int x = 0; x < beam_image_width; ++x) {
      const float side = (float(x) + 0.5f - float(beam_image_width) * 0.5f) / (float(beam_image_width) * 0.5f) / half;
      const float across = unit(1.0f - side * side);
      alpha[y * beam_image_width + x] = uint8_t(255.0f * along * across * across + 0.5f);
    }
  }
}

}
