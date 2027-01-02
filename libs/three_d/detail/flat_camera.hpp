#pragma once

#include <algorithm>

// What a Projection3D::Flat camera is to the renderer. Size on the screen does not depend on distance, so
// there is no division by it, and a stored depth is linear in distance instead of in one over it. Both are
// linear on the screen, so the rasterizer takes either. Pip3D sees this file as BlitFlatCamera.hpp.
namespace sdk::flat_detail {

// Stored depths at the near and the far plane. Larger is nearer, and 0 is background. The room at both
// ends holds what rounding adds.
inline constexpr float nearest = 32765.0f, farthest = 2.0f;

// A stored depth as a function of a world position.
struct Depth {
  float x = 0, y = 0, z = 0, constant = 0;
  // False for a perspective camera; the rest then means nothing.
  bool on = false;

  template<class Vector> float at(const Vector &p) const noexcept { return x * p.x + y * p.y + z * p.z + constant; }
};

struct View {
  // Unit direction of the view.
  float forward[3]{};
  // World to clip space, column-major. The last row is 0, 0, 0, 1.
  float matrix[16]{};
  Depth depth{};
  float near_plane = 0, far_plane = 0;
  // Every ray runs parallel. What only asks from which side a surface is seen gets an eye this far behind
  // the camera: the directions to it differ by less than a seventh of a degree across the view.
  float eye_distance = 0;
  float pixels_per_metre = 0;

  // The distance from the camera along its view at a stored depth.
  double distance(double stored) const noexcept {
    return double(near_plane) + (double(nearest) - stored) * (double(far_plane) - double(near_plane)) / (double(nearest) - double(farthest));
  }
  // The stored depth at a distance from the camera along its view, and the same going on beyond both planes.
  float stored(double distance) const noexcept { return float(std::clamp(stored_beyond(distance), double(farthest), double(nearest))); }
  double stored_beyond(double distance) const noexcept {
    return double(nearest) + (double(farthest) - double(nearest)) * (distance - double(near_plane)) / (double(far_plane) - double(near_plane));
  }
};

}
