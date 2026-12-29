#pragma once

namespace blit {
  struct Vec2;

  /// @brief A 3x3 matrix for 2D affine transforms (rotation, scale and translation), applied to Vec2 and Point.
  /// Element vRC is row R, column C; vectors are treated as columns, so `a * b` applies `b` first.
  struct Mat3 {
    /// @name Elements
    /// @brief Row-major elements.
    /// @{
    float v00, v01, v02;
    float v10, v11, v12;
    float v20, v21, v22;
    /// @}

    /// @brief A matrix of zeros. Use identity() for a "do nothing" transform.
    Mat3();

    /// @brief Multiply in place: this = this * m.
    inline  Mat3& operator*= (const Mat3 &m) {
      float r00 = this->v00 * m.v00 + this->v01 * m.v10 + this->v02 * m.v20;
      float r01 = this->v00 * m.v01 + this->v01 * m.v11 + this->v02 * m.v21;
      float r02 = this->v00 * m.v02 + this->v01 * m.v12 + this->v02 * m.v22;
      float r10 = this->v10 * m.v00 + this->v11 * m.v10 + this->v12 * m.v20;
      float r11 = this->v10 * m.v01 + this->v11 * m.v11 + this->v12 * m.v21;
      float r12 = this->v10 * m.v02 + this->v11 * m.v12 + this->v12 * m.v22;
      float r20 = this->v20 * m.v00 + this->v21 * m.v10 + this->v22 * m.v20;
      float r21 = this->v20 * m.v01 + this->v21 * m.v11 + this->v22 * m.v21;
      float r22 = this->v20 * m.v02 + this->v21 * m.v12 + this->v22 * m.v22;

      this->v00 = r00; this->v01 = r01; this->v02 = r02;
      this->v10 = r10; this->v11 = r11; this->v12 = r12;
      this->v20 = r20; this->v21 = r21; this->v22 = r22;

      return *this;
    }

    /// @brief The identity transform.
    static Mat3 identity();
    /// @brief A rotation.
    /// @param a Angle in radians.
    static Mat3 rotation(float a);
    /// @brief A translation by `v`.
    static Mat3 translation(Vec2 v);
    /// @brief A scale by `v.x` horizontally and `v.y` vertically.
    static Mat3 scale(Vec2 v);
    /// @brief Invert in place. A singular matrix gives non-finite elements.
    void inverse();
  };

  /// @brief Matrix product `lhs * m`.
  inline Mat3 operator*  (Mat3 lhs, const Mat3 &m) { lhs *= m; return lhs; }

}
