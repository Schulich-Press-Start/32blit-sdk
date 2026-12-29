#pragma once
/*
extern "C" {
  #include <lua\lua.h>
  #include <lua\lualib.h>
  #include <lua\lauxlib.h>
}*/

namespace blit {

  struct Mat4;

  /// @brief A 3D vector of floats.
  struct Vec3 {
    /// @brief X component.
    float x;
    /// @brief Y component.
    float y;
    /// @brief Z component.
    float z;

    /// @brief A vector from components (all 0 by default).
    constexpr Vec3(const float x = 0, const float y = 0, const float z = 0) : x(x), y(y), z(z) {}

    /// @name Compound arithmetic
    /// @brief Component-wise arithmetic in place; multiplying by a Mat4 applies transform().
    /// @{
    inline Vec3& operator-= (const Vec3 &a) { x -= a.x; y -= a.y;  z -= a.z; return *this; }
    inline Vec3& operator+= (const Vec3 &a) { x += a.x; y += a.y;  z += a.z; return *this; }
    inline Vec3& operator*= (const float a) { x *= a;   y *= a;    z *= a;   return *this; }
    inline Vec3& operator*= (const Mat4 &a) { this->transform(a); return *this; }
    inline Vec3& operator*= (const Vec3 &a) { x *= a.x;   y *= a.y;    z *= a.z;   return *this; }
    inline Vec3& operator/= (const float a) { x /= a;   y /= a;    z /= a;   return *this; }
    inline Vec3& operator/= (const Vec3 &a) { x /= a.x;   y /= a.y;    z /= a.z;   return *this; }
    /// @}

    /// @brief Apply a 3D affine matrix in place.
    void   transform(const Mat4 &m);
    /// @brief Divide by the length, making a unit vector. A zero vector gives non-finite results.
    void   normalize();
    /// @brief The vector's length.
    float  length();
    /// @brief The cross product with `a`.
    Vec3   cross(const Vec3 &a);
    /// @brief The cross product with `*a`.
    Vec3   cross(const Vec3 *a);
    /// @brief The dot product with `a`.
    float  dot(const Vec3 &a);
    /// @brief The dot product with `*a`.
    float  dot(const Vec3 *a);
  };

  /// @name Vec3 operators
  /// @brief Component-wise arithmetic and negation; multiplying by a Mat4 applies Vec3::transform().
  /// @{
  inline Vec3 operator-  (Vec3 lhs, const Vec3 &rhs) { lhs -= rhs; return lhs; }
  inline Vec3 operator-  (const Vec3 &rhs) { return Vec3(-rhs.x, -rhs.y, -rhs.z); }
  inline Vec3 operator+  (Vec3 lhs, const Vec3 &rhs) { lhs += rhs; return lhs; }
  inline Vec3 operator*  (Vec3 lhs, const float a) { lhs *= a; return lhs; }
  inline Vec3 operator*  (Vec3 lhs, const Mat4 &a) { lhs *= a; return lhs; }
  inline Vec3 operator*  (Vec3 lhs, const Vec3 &rhs) { lhs *= rhs; return lhs; }
  inline Vec3 operator/  (Vec3 lhs, const float a) { lhs /= a; return lhs; }
  inline Vec3 operator/  (Vec3 lhs, const Vec3 &rhs) { lhs /= rhs; return lhs; }
  /// @}

  /*
  void register_vec3lib(lua_State *L);
  vec3 *push_vec3(lua_State* L, float x = 0, float y = 0, float z = 0);
  vec3 *push_vec3(lua_State* L, const vec3 &v);*/
}
