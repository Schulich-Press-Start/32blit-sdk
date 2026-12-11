#pragma once

#include "registry.hpp"

namespace sdk {
  /// @brief An axis-aligned rectangle in world pixels (y down), as returned by bounds().
  struct Box { float left, top, right, bottom; };
  /** @var Box::left
      @brief Left edge in world pixels. */
  /** @var Box::top
      @brief Top edge in world pixels. */
  /** @var Box::right
      @brief Right edge in world pixels: left plus the width. */
  /** @var Box::bottom
      @brief Bottom edge in world pixels: top plus the height. */

  /// @brief The world-space box of a collider on an entity.
  /// @param position The entity's position.
  /// @param collider Its collider; the offset is added to the position.
  /// @return The box; empty (zero or negative size) when the collider is disabled.
  inline Box bounds(const Transform2D &position, const BoxCollider2D &collider) {
    const float left = position.x + collider.offset_x, top = position.y + collider.offset_y;
    return {left, top, left + collider.width, top + collider.height};
  }

  /// @brief The vertical middle of a box.
  /// @param box The box.
  /// @return (top + bottom) / 2 in world pixels.
  inline float center_y(Box box) { return (box.top + box.bottom) * 0.5f; }

  /// @brief Test whether two boxes share a positive area.
  /// Disabled (empty) boxes and boxes that merely touch do not overlap.
  /// @param a One box.
  /// @param b The other box.
  /// @return true when the boxes overlap.
  inline bool overlaps(Box a, Box b) {
    return a.left < a.right && a.top < a.bottom && b.left < b.right && b.top < b.bottom &&
           a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
  }
}
