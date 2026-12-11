#pragma once

#include <algorithm>
#include <cstdint>

#include "point.hpp"
#include "size.hpp"

namespace blit {

  /// @brief An axis-aligned rectangle: top-left corner (x, y) and size (w, h) in whole pixels.
  /// The right and bottom edges, x + w and y + h, are outside the rectangle.
  struct Rect {

    /// @brief Left edge.
    int32_t x = 0;
    /// @brief Top edge.
    int32_t y = 0;
    /// @brief Width.
    int32_t w = 0;
    /// @brief Height.
    int32_t h = 0;

    /// @brief An empty rectangle at the origin.
    Rect() = default;
    /// @brief A rectangle from its top-left and bottom-right corners (the bottom-right is outside).
    constexpr Rect(Point tl, Point br) : x(tl.x), y(tl.y), w(br.x - tl.x), h(br.y - tl.y) {}
    /// @brief A rectangle from its top-left corner and size.
    constexpr Rect(Point tl, Size s) : x(tl.x), y(tl.y), w(s.w), h(s.h) {}
    /// @brief A rectangle from position and size.
    constexpr Rect(int32_t x, int32_t y, int32_t w, int32_t h) : x(x), y(y), w(w), h(h) {}

    /// @brief Scale position and size in place, truncating toward zero.
    inline Rect& operator*= (const float a) { x = static_cast<int32_t>(x * a); y = static_cast<int32_t>(y * a); w = static_cast<int32_t>(w * a); h = static_cast<int32_t>(h * a); return *this; }

    /// @brief The size.
    /// @return Size(w, h).
    Size size() const {
      return Size(w, h);
    }

    /// @brief Test for no area.
    /// @return true when the width or height is 0 or negative.
    bool empty() const {
      return w <= 0 || h <= 0;
    }

    /// @brief Test whether a point lies inside.
    /// @return true for x <= p.x < x + w and y <= p.y < y + h.
    bool contains(const Point &p) const {
      return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h;
    }

    /// @brief Test whether another rectangle lies strictly inside this one.
    /// @return true when `p` is inside and does not reach the right or bottom edge.
    bool contains(const Rect &p) const {
      return p.x >= x && p.y >= y && p.x + p.w < x + w && p.y + p.h < y + h;
    }

    /// @brief Test whether two rectangles overlap or touch.
    /// @return true when they share any point, including rectangles that only touch along an edge.
    bool intersects(const Rect &r) const {
      return !(x > r.x + r.w || x + w < r.x || y > r.y + r.h || y + h < r.y);
    }

    /// @brief The overlap of two rectangles.
    /// @return The shared area; empty() is true when they do not overlap.
    Rect intersection(const Rect &r) const {
      return Rect(
        std::max(x, r.x),
        std::max(y, r.y),
        std::min(x + w, r.x + r.w) - std::max(x, r.x),
        std::min(y + h, r.y + r.h) - std::max(y, r.y));
    }

    // TODO: hate this function name
    //
    // clips a destination rect to fit into the clipping rectangle
    // also offsets and scales the src rect equivalently.
    // modifies the supplied src/dest rects
    //
    // user should check if dest is empty (in which case src is
    // not modified) to determine if intersection occurred
    //
    // usage: clip.clip_src_dest(src, dest)
    //
    // !! ouch, this description is poor.
  /*  void clip_src_dest(rect &src, rect &dest) {
      rect cdr = intersection(dest);  // clipped destination rect

      if (cdr.empty())
        return; // after clipping there is nothing to draw

      float sx = (src.w) / float(dest.w);
      float sy = (src.h) / float(dest.h);

      // offset source rect to accommodate for clipped destination rect
      uint8_t l = cdr.x - dest.x; // top left corner
      uint8_t t = cdr.y - dest.y;

      src.x += (sx * l);
      src.y += (sy * t);

      uint8_t w = cdr.w - dest.w;
      uint8_t h = cdr.h - dest.h;

      src.w = cdr.w * sx;
      src.h = cdr.h * sy;
    }*/

    /// @brief Shrink by `v` pixels on every side.
    void deflate(int32_t v) {
      x += v;
      y += v;
      w -= 2 * v;
      h -= 2 * v;
    }

    /// @brief Grow by `v` pixels on every side.
    void inflate(int32_t v) {
      x -= v;
      y -= v;
      w += 2 * v;
      h += 2 * v;
    }

    /// @brief The nearest point to `p` inside the rectangle, where the right and bottom edges count as inside.
    Point clamp(Point p) const {
      return Point(
        p.x < x ? x : (p.x > x + w ? x + w : p.x),
        p.y < y ? y : (p.y > y + h ? y + h : p.y));
    }

    /// @brief Top-left corner.
    Point tl() const {
      return Point(x, y);
    }

    /// @brief Top-right corner (x + w, y).
    Point tr() const {
      return Point(x + w, y);
    }

    /// @brief Bottom-left corner (x, y + h).
    Point bl() const {
      return Point(x, y + h);
    }

    /// @brief Bottom-right corner (x + w, y + h).
    Point br() const {
      return Point(x + w, y + h);
    }

    /// @brief Centre point, rounded toward zero.
    Point center() const {
      return Point(x + w/2, y + h/2);
    }

  };

  /// @name Rect operators
  /// @brief Scaling (truncating toward zero) and comparison.
  /// @{
  inline Rect operator*  (Rect lhs, const float a) { lhs *= a; return lhs; }
  inline bool operator== (const Rect &lhs, const Rect &rhs) { return lhs.x == rhs.x && lhs.y == rhs.y && lhs.w == rhs.w && lhs.h == rhs.h; }
  inline bool operator!= (const Rect &lhs, const Rect &rhs) { return !(lhs == rhs); }
  /// @}
}
