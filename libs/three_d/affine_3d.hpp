#pragma once
#include "three_d.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace sdk {
  /// Row-major 3x4 affine matrix. Translation is m[3], m[7], m[11].
  struct Affine3D {
    /// @brief Rows of the matrix, four values each; the default is the identity.
    std::array<float, 12> m{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
  };

  // Math runs in double with every float input widened explicitly, so 32blit's
  // -Werror=double-promotion and -fsingle-precision-constant builds accept it.

  /// @brief Test that every component is finite.
  inline bool affine3d_finite(const Affine3D &value) noexcept {
    for(float component : value.m) if(!std::isfinite(component)) return false;
    return true;
  }

  /// Requires a normalizable quaternion; invalid input produces a nonfinite matrix.
  inline Affine3D affine3d(const Transform3DValue &value) noexcept {
    const double qx = value.rotation_x, qy = value.rotation_y, qz = value.rotation_z, qw = value.rotation_w;
    const double norm = qx * qx + qy * qy + qz * qz + qw * qw;
    Affine3D result;
    if(!std::isfinite(norm) || norm <= 0) {
      result.m.fill(std::numeric_limits<float>::quiet_NaN());
      return result;
    }
    const double inverse = 1 / std::sqrt(norm);
    const double x = qx * inverse, y = qy * inverse, z = qz * inverse, w = qw * inverse;
    const double sx = value.scale.x, sy = value.scale.y, sz = value.scale.z;
    result.m = {
      float((1 - 2 * (y * y + z * z)) * sx),
      float(2 * (x * y - z * w) * sy),
      float(2 * (x * z + y * w) * sz), value.position.x,
      float(2 * (x * y + z * w) * sx),
      float((1 - 2 * (x * x + z * z)) * sy),
      float(2 * (y * z - x * w) * sz), value.position.y,
      float(2 * (x * z - y * w) * sx),
      float(2 * (y * z + x * w) * sy),
      float((1 - 2 * (x * x + y * y)) * sz), value.position.z
    };
    return result;
  }

  /// @brief Combine a parent and a child transform: the result applies local first, then parent.
  inline Affine3D affine3d_multiply(const Affine3D &parent, const Affine3D &local) noexcept {
    Affine3D result;
    const auto l = [&](unsigned index) { return double(local.m[index]); };
    for(unsigned row = 0; row < 3; ++row) {
      const double p0 = parent.m[row * 4], p1 = parent.m[row * 4 + 1];
      const double p2 = parent.m[row * 4 + 2], p3 = parent.m[row * 4 + 3];
      for(unsigned column = 0; column < 3; ++column)
        result.m[row * 4 + column] = float(p0 * l(column) + p1 * l(4 + column) + p2 * l(8 + column));
      result.m[row * 4 + 3] = float(p0 * l(3) + p1 * l(7) + p2 * l(11) + p3);
    }
    return result;
  }

  /// @brief Transform a point (rotation, scale and translation).
  inline Vec3D affine3d_point(const Affine3D &matrix, Vec3D point) noexcept {
    const auto &m = matrix.m;
    const double x = point.x, y = point.y, z = point.z;
    return {
      float(double(m[0]) * x + double(m[1]) * y + double(m[2]) * z + double(m[3])),
      float(double(m[4]) * x + double(m[5]) * y + double(m[6]) * z + double(m[7])),
      float(double(m[8]) * x + double(m[9]) * y + double(m[10]) * z + double(m[11]))
    };
  }

  /// @brief Transform a direction (no translation).
  inline Vec3D affine3d_vector(const Affine3D &matrix, Vec3D vector) noexcept {
    const auto &m = matrix.m;
    const double x = vector.x, y = vector.y, z = vector.z;
    return {
      float(double(m[0]) * x + double(m[1]) * y + double(m[2]) * z),
      float(double(m[4]) * x + double(m[5]) * y + double(m[6]) * z),
      float(double(m[8]) * x + double(m[9]) * y + double(m[10]) * z)
    };
  }

  /// @brief Test whether a matrix could be inverted, without computing the inverse.
  /// This is the determinant of the 3x3 part, so it costs a few multiplies rather than a
  /// division and a full adjugate: use it to reject a flat matrix on a path that will not use
  /// the inverse, and call affine3d_inverse() when you need the inverse anyway.
  /// @param matrix The matrix to test.
  /// @return false when any entry is non-finite or the 3x3 part has no inverse.
  inline bool affine3d_invertible(const Affine3D &matrix) noexcept {
    if(!affine3d_finite(matrix)) return false;
    const auto v = [&](unsigned index) { return double(matrix.m[index]); };
    double scale = 0;
    for(unsigned row = 0; row < 3; ++row)
      for(unsigned column = 0; column < 3; ++column)
        scale = std::max(scale, std::fabs(v(row * 4 + column)));
    if(scale == 0) return false;
    const double a = v(0) / scale, b = v(1) / scale, c = v(2) / scale;
    const double d = v(4) / scale, e = v(5) / scale, f = v(6) / scale;
    const double g = v(8) / scale, h = v(9) / scale, i = v(10) / scale;
    const double determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    return std::isfinite(determinant) && determinant != 0;
  }

  /// @brief Invert a matrix.
  /// @return false, leaving output unchanged, when the matrix is not finite or not invertible.
  inline bool affine3d_inverse(const Affine3D &matrix, Affine3D &output) noexcept {
    if(!affine3d_finite(matrix)) return false;
    const auto v = [&](unsigned index) { return double(matrix.m[index]); };
    double scale = 0;
    for(unsigned row = 0; row < 3; ++row)
      for(unsigned column = 0; column < 3; ++column)
        scale = std::max(scale, std::fabs(v(row * 4 + column)));
    if(scale == 0) return false;
    const double a = v(0) / scale, b = v(1) / scale, c = v(2) / scale;
    const double d = v(4) / scale, e = v(5) / scale, f = v(6) / scale;
    const double g = v(8) / scale, h = v(9) / scale, i = v(10) / scale;
    const double determinant = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if(!std::isfinite(determinant) || determinant == 0) return false;
    const double factor = 1 / (determinant * scale);
    const double inverse[9] = {
      (e * i - f * h) * factor, (c * h - b * i) * factor, (b * f - c * e) * factor,
      (f * g - d * i) * factor, (a * i - c * g) * factor, (c * d - a * f) * factor,
      (d * h - e * g) * factor, (b * g - a * h) * factor, (a * e - b * d) * factor
    };
    Affine3D result;
    for(unsigned row = 0; row < 3; ++row) {
      for(unsigned column = 0; column < 3; ++column)
        result.m[row * 4 + column] = float(inverse[row * 3 + column]);
      result.m[row * 4 + 3] = float(-(inverse[row * 3] * v(3) + inverse[row * 3 + 1] * v(7) + inverse[row * 3 + 2] * v(11)));
    }
    if(!affine3d_finite(result)) return false;
    output = result;
    return true;
  }

  /// Reject shear/reflection rather than discarding it when a rigid pose is required.
  inline bool affine3d_to_trs(const Affine3D &matrix, Transform3DValue &output) noexcept {
    if(!affine3d_finite(matrix)) return false;
    const auto &m = matrix.m;
    const auto v = [&](unsigned index) { return double(m[index]); };
    const double sx = std::hypot(v(0), v(4), v(8));
    const double sy = std::hypot(v(1), v(5), v(9));
    const double sz = std::hypot(v(2), v(6), v(10));
    if(sx <= 0 || sy <= 0 || sz <= 0) return false;
    const double r00 = v(0) / sx, r10 = v(4) / sx, r20 = v(8) / sx;
    const double r01 = v(1) / sy, r11 = v(5) / sy, r21 = v(9) / sy;
    const double r02 = v(2) / sz, r12 = v(6) / sz, r22 = v(10) / sz;
    constexpr double tolerance = 0.00002;
    if(std::fabs(r00*r01+r10*r11+r20*r21) > tolerance ||
       std::fabs(r00*r02+r10*r12+r20*r22) > tolerance ||
       std::fabs(r01*r02+r11*r12+r21*r22) > tolerance) return false;
    const double determinant = r00*(r11*r22-r12*r21)-r01*(r10*r22-r12*r20)+r02*(r10*r21-r11*r20);
    if(determinant <= 0) return false;
    double x, y, z, w;
    const double trace = r00+r11+r22;
    if(trace > 0) {
      const double s = std::sqrt(trace+1)*2;
      w = s/4; x = (r21-r12)/s; y = (r02-r20)/s; z = (r10-r01)/s;
    } else if(r00 > r11 && r00 > r22) {
      const double s = std::sqrt(1+r00-r11-r22)*2;
      w = (r21-r12)/s; x = s/4; y = (r01+r10)/s; z = (r02+r20)/s;
    } else if(r11 > r22) {
      const double s = std::sqrt(1+r11-r00-r22)*2;
      w = (r02-r20)/s; x = (r01+r10)/s; y = s/4; z = (r12+r21)/s;
    } else {
      const double s = std::sqrt(1+r22-r00-r11)*2;
      w = (r10-r01)/s; x = (r02+r20)/s; y = (r12+r21)/s; z = s/4;
    }
    const double norm = std::sqrt(x*x+y*y+z*z+w*w);
    if(!std::isfinite(norm) || norm <= 0) return false;
    Transform3DValue value{{m[3],m[7],m[11]},float(x/norm),float(y/norm),float(z/norm),float(w/norm),
                           {float(sx),float(sy),float(sz)}};
    if(!affine3d_finite(affine3d(value))) return false;
    output = value;
    return true;
  }
}
