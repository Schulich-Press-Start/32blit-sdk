#pragma once

#include "registry.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace editor {
  /// @brief A rectangle of whole pixels.
  struct PixelBox {
    int left = 0, top = 0, width = 0, height = 0;
  };

  /// @brief Finds the pixels of an image region that are not fully transparent.
  /// @param rgba Image pixels, four bytes each.
  /// @param image_width Image width in pixels.
  /// @param region Part of the image to search; must lie inside it.
  /// @return The smallest box around them, relative to the region; empty when every pixel is transparent.
  inline std::optional<PixelBox> visible_pixels(const uint8_t *rgba, int image_width, PixelBox region) {
    int left = region.width, top = region.height, right = -1, bottom = -1;
    for(int y = 0; y < region.height; ++y) for(int x = 0; x < region.width; ++x) {
      if(!rgba[(size_t(region.top + y) * size_t(image_width) + size_t(region.left + x)) * 4 + 3]) continue;
      left = std::min(left, x);
      top = std::min(top, y);
      right = std::max(right, x);
      bottom = std::max(bottom, y);
    }
    if(right < 0) return std::nullopt;
    return PixelBox{left, top, right - left + 1, bottom - top + 1};
  }

  /// @brief Places a box of sprite pixels on the entity, the way the sprite is drawn.
  /// @param sprite The entity's sprite, for its offset and mirroring.
  /// @param frame_width Width of a sprite frame in pixels.
  /// @param part Part of the frame, in its own pixels.
  /// @param box Collider to change; category and mask stay.
  inline void fit_box(const sdk::Sprite &sprite, int frame_width, PixelBox part, sdk::BoxCollider2D &box) {
    box.offset_x = sprite.offset_x + float(sprite.flip_x ? frame_width - part.left - part.width : part.left);
    box.offset_y = sprite.offset_y + float(part.top);
    box.width = float(part.width);
    box.height = float(part.height);
  }
}
