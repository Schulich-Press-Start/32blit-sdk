#pragma once
#include "three_d.hpp"
#include <cmath>

namespace sdk {
  /// @brief Whether every component is a finite number.
  /// @param v Vector to check.
  /// @return False if any component is infinite or NaN.
  inline bool vec3d_finite(Vec3D v) noexcept { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

  /// @brief Component-wise difference.
  /// @param a Vector to subtract from.
  /// @param b Vector to subtract.
  /// @return a - b.
  inline Vec3D vec3d_subtract(Vec3D a, Vec3D b) noexcept { return {a.x - b.x, a.y - b.y, a.z - b.z}; }

  /// @brief Cross product, perpendicular to both inputs (right-handed).
  /// @param a First vector.
  /// @param b Second vector.
  /// @return a x b.
  inline Vec3D vec3d_cross(Vec3D a, Vec3D b) noexcept {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
  }

  /// @brief Dot product, accumulated in double so long or nearly parallel vectors keep their precision.
  /// @param a First vector.
  /// @param b Second vector.
  /// @return a . b.
  inline double vec3d_dot(Vec3D a, Vec3D b) noexcept {
    return double(a.x) * double(b.x) + double(a.y) * double(b.y) + double(a.z) * double(b.z);
  }

  /// @brief Scale a vector to length 1.
  /// @param value Vector to normalize; unchanged on failure.
  /// @return False for a zero, nearly zero or non-finite vector.
  inline bool vec3d_normalize(Vec3D &value) noexcept {
    // Explicit widening keeps 32blit's -Werror=double-promotion and -fsingle-precision-constant builds working.
    constexpr double min_length = 1e-12;
    const double length = std::sqrt(vec3d_dot(value, value));
    if(!vec3d_finite(value) || !std::isfinite(length) || length <= min_length) return false;
    value = {float(double(value.x) / length), float(double(value.y) / length), float(double(value.z) / length)};
    return true;
  }

  /// @brief Unit forward, right and up axes of a camera, checking its settings like Renderer3D::set_camera.
  /// @param camera Camera to read.
  /// @param forward Receives the unit view direction.
  /// @param right Receives the unit screen-right direction.
  /// @param up Receives the unit screen-up direction.
  /// @return False for an invalid camera (non-finite, degenerate up, or out-of-range planes and field of view).
  inline bool camera_basis3d(const Camera3DValue &camera, Vec3D &forward, Vec3D &right, Vec3D &up) noexcept {
    if(!vec3d_finite(camera.position) || !vec3d_finite(camera.target) || !vec3d_finite(camera.up) ||
       !std::isfinite(camera.fov_degrees) || camera.fov_degrees < 1 || camera.fov_degrees > 179 ||
       !std::isfinite(camera.near_plane) || camera.near_plane < .001f || !std::isfinite(camera.far_plane) ||
       camera.far_plane < camera.near_plane + .1f || !std::isfinite(camera.aspect_ratio) || camera.aspect_ratio < 0)
      return false;
    forward = vec3d_subtract(camera.target, camera.position);
    if(!vec3d_normalize(forward)) return false;
    right = vec3d_cross(forward, camera.up);
    if(!vec3d_normalize(right)) return false;
    up = vec3d_cross(right, forward);
    return vec3d_normalize(up);
  }

  // Its default aspect follows the compiled render size, so each size gets its own copy.
  BLIT3D_VARIANT_BEGIN
  /// @brief The volume a camera can see, for skipping objects that are off screen.
  class Frustum3D {
  public:
    /// @brief Build the six planes of a camera's view volume.
    /// @param camera Camera to cull for. An aspect_ratio of 0 uses the compiled render size.
    explicit Frustum3D(const Camera3DValue &camera) noexcept {
      Vec3D forward, right, up;
      if(!camera_basis3d(camera, forward, right, up)) return;
      float aspect = camera.aspect_ratio;
      if(aspect == 0) aspect = float(Renderer3D::render_width()) / float(Renderer3D::render_height());
      const float half_turn = 3.14159265f / 360.0f;
      const float vertical = std::tan(camera.fov_degrees * half_turn);
      const float horizontal = vertical * aspect;
      // Inward normals: a point p is inside a plane when dot(normal, p) + offset >= 0.
      set(0, forward, camera.position, -camera.near_plane);
      set(1, scaled(forward, -1), camera.position, camera.far_plane);
      set(2, add(scaled(forward, horizontal), right), camera.position, 0);
      set(3, add(scaled(forward, horizontal), scaled(right, -1)), camera.position, 0);
      set(4, add(scaled(forward, vertical), up), camera.position, 0);
      set(5, add(scaled(forward, vertical), scaled(up, -1)), camera.position, 0);
      valid_ = true;
    }

    /// @brief Whether the camera settings were valid.
    /// @return False if the camera could not be read; such a frustum keeps no boxes.
    bool valid() const noexcept { return valid_; }

    /// @brief Test an axis-aligned box against the view volume.
    ///
    /// Conservative: a box near a corner of the volume may be kept although no part of it is visible.
    /// @param min Smallest corner of the box.
    /// @param max Largest corner of the box.
    /// @return False only if the box is entirely outside the volume.
    bool intersects_box(Vec3D min, Vec3D max) const noexcept {
      if(!valid_) return false;
      for(const auto &plane : planes_) {
        // The corner furthest along the inward normal is the last one to leave the plane.
        const Vec3D corner{plane.normal.x >= 0 ? max.x : min.x, plane.normal.y >= 0 ? max.y : min.y,
                           plane.normal.z >= 0 ? max.z : min.z};
        if(plane.normal.x * corner.x + plane.normal.y * corner.y + plane.normal.z * corner.z + plane.offset < 0)
          return false;
      }
      return true;
    }

  private:
    struct Plane {
      Vec3D normal;
      float offset = 0;
    };

    static Vec3D scaled(Vec3D v, float s) noexcept { return {v.x * s, v.y * s, v.z * s}; }
    static Vec3D add(Vec3D a, Vec3D b) noexcept { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

    // A point p is inside when dot(normal, p - origin) + shift >= 0.
    void set(int index, Vec3D normal, Vec3D origin, float shift) noexcept {
      planes_[index].normal = normal;
      planes_[index].offset = -(normal.x * origin.x + normal.y * origin.y + normal.z * origin.z) + shift;
    }

    Plane planes_[6];
    bool valid_ = false;
  };
  BLIT3D_VARIANT_END
}
