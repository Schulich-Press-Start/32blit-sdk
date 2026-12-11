#pragma once

#include <cmath>

namespace blit {

  struct Mat3;

  /// @brief A 2D vector of floats, used for positions, velocities and directions. y grows down on screen.
  struct Vec2 {
    /// @brief Horizontal component.
    float x;
    /// @brief Vertical component.
    float y;

    /// @brief A vector from components (both 0 by default).
    explicit constexpr Vec2(const float x = 0, const float y = 0) : x(x), y(y) {}

    /// @name Compound arithmetic
    /// @brief Component-wise arithmetic in place; multiplying by a Mat3 applies transform().
    /// @{
    inline Vec2& operator-= (const Vec2 &a) { x -= a.x; y -= a.y; return *this; }
    inline Vec2& operator+= (const Vec2 &a) { x += a.x; y += a.y; return *this; }
    inline Vec2& operator*= (const float a) { x *= a;   y *= a;   return *this; }
    inline Vec2& operator*= (const Mat3 &a) { this->transform(a); return *this; }
    inline Vec2& operator*= (const Vec2 &a) { x *= a.x; y *= a.y; return *this; }
    inline Vec2& operator/= (const float a) { x /= a;   y /= a;   return *this; }
    inline Vec2& operator/= (const Vec2 &a) { x /= a.x;   y /= a.y;   return *this; }
    /// @}

    /// @brief Apply a 2D affine matrix (rotation, scale and translation) in place.
    void   transform(const Mat3 &m);

    /**
     * Divide vector by its length
     */
    inline void   normalize() { float d = this->length(); x /= d; y /= d; }

    /**
     * Return length of vector
     *
     * \return length
     */
    inline float  length() { return sqrtf(x * x + y * y); }

    /**
     * Return the cross product of two vectors
     *
     * \param a `vec2` vector
     * \return `float` cross product
     */
    inline float   cross(const Vec2 &a) { return x * a.y - y * a.x; }

    /**
     * Return the cross product of two vectors
     *
     * \param a `vec2` vector
     * \return `float` cross product
     */
    inline float   cross(const Vec2 *a) { return x * a->y - y * a->x; }

    /**
     * Return the dot product of two vectors
     *
     * \param a `vec2` vector
     * \return `float` cross product
     */
    inline float  dot(const Vec2 &a) { return (x * a.x) + (y * a.y); }

    /**
     * Return the dot product of two vectors
     *
     * \param a `vec2` vector
     * \return `float` cross product
     */
    inline float  dot(const Vec2 *a) { return (x * a->x) + (y * a->y); }

    /**
     * Rotate the vector
     *
     * Performs an in-place rotation on the vector
     *
     * \param a `float` angle of rotation (radians)
     */
    void   rotate(float a);

    /**
     * Get the signed angle from this vector to another, in radians from -pi to pi.
     *
     * \param o The other vector.
     */
    float   angle(Vec2 o);
    /// @brief The direction from point `o` to this point, in radians (atan2 of the difference).
    /// @param o The other point.
    float   angle_to(Vec2 o);

    /// @brief Normalise `v` in place and return a copy of the result.
    /// @param v The vector to normalise; it is changed.
    static Vec2   normalize(Vec2 &v) { float d = v.length(); return Vec2(v.x /= d, v.y /= d); }
  };

  /// @name Vec2 operators
  /// @brief Component-wise arithmetic and negation; multiplying by a Mat3 applies Vec2::transform().
  /// @{
  inline Vec2 operator-  (Vec2 lhs, const Vec2 &rhs) { lhs -= rhs; return lhs; }
  inline Vec2 operator-  (const Vec2 &rhs) { return Vec2(-rhs.x, -rhs.y); }
  inline Vec2 operator+  (Vec2 lhs, const Vec2 &rhs) { lhs += rhs; return lhs; }
  inline Vec2 operator*  (Vec2 lhs, const float a) { lhs *= a; return lhs; }
  inline Vec2 operator*  (Vec2 lhs, const Mat3 &a) { lhs *= a; return lhs; }
  inline Vec2 operator*  (Vec2 lhs, const Vec2 &rhs) { lhs *= rhs; return lhs; }
  inline Vec2 operator/  (Vec2 lhs, const float a) { lhs /= a; return lhs; }
  inline Vec2 operator/  (Vec2 lhs, const Vec2 &rhs) { lhs.x /= rhs.x; lhs.y /= rhs.y; return lhs; }
  /// @}

}
