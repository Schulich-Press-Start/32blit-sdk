#pragma once

#include "../affine_3d.hpp"
#include "effect_view.hpp"

namespace sdk::effects {

// A soft shaft of light as one alpha billboard that turns about its own axis toward the eye. The
// billboard uses mode Fixed, pivot_x 0.5, pivot_y 1, the beam's widest width and its length.

// Wide enough that its columns do not show as stripes from two metres away.
inline constexpr int beam_image_width = 64, beam_image_height = 64;

struct BeamPose {
  // Usable from any eye, also where the beam has faded out.
  Affine3D pose{};
  // Multiplies the beam's strength; 0 means there is nothing to draw.
  float opacity = 0;
};

// The beam starts at the origin of `world` and shines along its -y axis for `length` of its own units.
// Its widths grow with the other two axes.
inline BeamPose beam_pose(const Affine3D &world, Vec3D eye, float length, float widest) noexcept {
  const auto &m = world.m;
  BeamPose result;
  const Vec3D top{m[3], m[7], m[11]}, along{m[1], m[5], m[9]};
  const float scale = effects::length(along);
  const float across = std::sqrt(effects::length({m[0], m[4], m[8]}) * effects::length({m[2], m[6], m[10]}));
  if(!(scale > 0) || !(across > 0) || !std::isfinite(scale) || !std::isfinite(across) || !(length > 0) || !(widest > 0)) return result;
  const Vec3D up{along.x / scale, along.y / scale, along.z / scale};
  const Vec3D to_eye{eye.x - top.x, eye.y - top.y, eye.z - top.z};
  const float height = float(vec3d_dot(to_eye, up)), distance = effects::length(to_eye);
  Vec3D right = vec3d_cross(up, to_eye);
  const float off_axis = effects::length(right);
  // Straight along the axis there is no side to show.
  const float side = distance > 0 ? smooth(0.1f, 0.4f, off_axis / distance) : 0;
  const float past = std::max({height, -height - length * scale, 0.0f});
  const float outside = std::sqrt(off_axis * off_axis + past * past) - widest * across * 0.25f;
  result.opacity = side * smooth(0, 0.5f, outside);
  // On the axis every side is as good as another.
  if(!vec3d_normalize(right)) {
    right = vec3d_cross(up, std::fabs(up.y) < 0.9f ? Vec3D{0, 1, 0} : Vec3D{1, 0, 0});
    vec3d_normalize(right);
  }
  const Vec3D facing = vec3d_cross(right, up);
  result.pose.m = {right.x * across, up.x * scale, facing.x * across, top.x, right.y * across, up.y * scale,
                   facing.y * across, top.y,       right.z * across,  up.z * scale, facing.z * across, top.z};
  return result;
}

// The light at one distance down the beam, as a share of its length.
struct BeamRow {
  // Half the lit width as a share of half the billboard's.
  float half = 1;
  float light = 0;
  // From 0 to 1; `side` is -1 at the left edge of the billboard and 1 at the right one.
  float at(float side) const noexcept {
    const float off = side / half, across = unit(1.0f - off * off);
    return light * across * across;
  }
};

inline BeamRow beam_row(float start_width, float end_width, float down) noexcept {
  const float widest = std::max({start_width, end_width, 1e-6f});
  const float start = std::max(start_width, 0.0f) / widest, end = std::max(end_width, 0.0f) / widest;
  // Never thinner than about one texel, or a narrow lamp would break into dots.
  const float half = std::max(start + (end - start) * down, 2.2f / float(beam_image_width));
  // The same light spread over a wider beam is weaker, and dust swallows the rest of it.
  return {half, smooth(0, 0.15f, down) * (1.0f - smooth(0.3f, 1.0f, down)) * (0.45f + 0.55f * std::min(start / half, 1.0f))};
}

// Two beams with the same taper have the same image, whatever their size.
inline float beam_taper(float start_width, float end_width) noexcept {
  return (start_width - end_width) / std::max({start_width, end_width, 1e-6f});
}

// Coverage of the beam, top row at the lamp, for a white texture tinted by the billboard's colour. Call
// while loading or when the taper changes; `alpha` has beam_image_width * beam_image_height entries.
inline void build_beam_image(float start_width, float end_width, uint8_t *alpha) noexcept {
  constexpr float middle = float(beam_image_width) * 0.5f;
  for(int y = 0; y < beam_image_height; ++y) {
    const BeamRow row = beam_row(start_width, end_width, (float(y) + 0.5f) / float(beam_image_height));
    for(int x = 0; x < beam_image_width; ++x) {
      const float value = 255.0f * row.at((float(x) + 0.5f - middle) / middle);
      // A dark room has few RGB565 steps between black and a beam, so a smooth image would show stripes.
      const float rough = std::min({value, 255.0f - value, 7.0f}) * (float(bayer[y & 7][x & 7]) / 31.5f - 1.0f);
      alpha[y * beam_image_width + x] = uint8_t(value + rough + 0.5f);
    }
  }
}

}
