#pragma once

#include <cstdint>

#include "point.hpp"

namespace blit {

  /// @brief A width and height in whole pixels (or cells).
  struct Size {

    /// @brief Width.
    int32_t w = 0;
    /// @brief Height.
    int32_t h = 0;

    /// @brief A zero size.
    Size() = default;
    /// @brief A size from width and height.
    constexpr Size(int32_t w, int32_t h) : w(w), h(h) {}

    /// @name Scaling
    /// @brief Scale both dimensions in place, truncating toward zero.
    /// @{

    inline Size& operator*= (const float a) { w = static_cast<int32_t>(w * a); h = static_cast<int32_t>(h * a); return *this; }
    inline Size& operator/= (const float a) { w = static_cast<int32_t>(w / a); h = static_cast<int32_t>(h / a); return *this; }
    inline Size& operator*= (const int a) { w = static_cast<int32_t>(w * a); h = static_cast<int32_t>(h * a); return *this; }
    inline Size& operator/= (const int a) { w = static_cast<int32_t>(w / a); h = static_cast<int32_t>(h / a); return *this; }
    /// @}

    /// @brief Test for no area.
    /// @return true when either dimension is 0 or negative.
    constexpr bool empty() const { return w <= 0 || h <= 0; }

    /// @brief The area.
    /// @return w * h.
    constexpr int32_t area() const { return w * h; }

    /// @brief Test whether a point lies inside a rectangle of this size at the origin.
    /// @return true for 0 <= x < w and 0 <= y < h.
    constexpr bool contains(const Point &p) const {
      return p.x >= 0 && p.y >= 0 && p.x < w && p.y < h;
    }

  };

  /// @name Size operators
  /// @brief Scaling (truncating toward zero) and comparison.
  /// @{
  inline Size operator/ (Size lhs, const float a) { lhs /= a; return lhs;}
  inline Size operator/ (Size lhs, const int a) { lhs /= a; return lhs; }
  inline Size operator* (Size lhs, const float a) { lhs *= a; return lhs; }
  inline Size operator* (Size lhs, const int a) {  lhs *= a; return lhs; }
  inline bool operator== (Size lhs, Size rhs) { return lhs.w == rhs.w && lhs.h == rhs.h; }
  inline bool operator!= (Size lhs, Size rhs) { return lhs.w != rhs.w || lhs.h != rhs.h; }
  /// @}

}
