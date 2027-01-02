#pragma once

#include "registry.hpp"

#include <imgui.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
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

  /// @brief Screen position of a point in the scene, given in world pixels.
  using CanvasProjection = std::function<ImVec2(double x, double y)>;

  /// @brief The part of a box that a drag moves: -1, 0 or 1 for the low side, neither or the high side of each axis.
  /// Neither on both axes moves the whole box.
  struct BoxHandle2D {
    int x = 0, y = 0;
  };
  /// @brief Applies a drag to a box. Dragged edges land on whole pixels and the box stays at least one pixel large.
  /// @param start The box when the drag began.
  /// @param handle What is dragged.
  /// @param dx Horizontal movement in world pixels.
  /// @param dy Vertical movement in world pixels.
  /// @param both Move the opposite side as well, instead of leaving it in place.
  /// @return The changed box.
  inline sdk::BoxCollider2D drag_box(const sdk::BoxCollider2D &start, BoxHandle2D handle, double dx, double dy, bool both) {
    auto box = start;
    const bool whole = !handle.x && !handle.y;
    const auto axis = [&](int side, double delta, float &offset, float &size) {
      if(!std::isfinite(delta) || delta == 0) return;
      if(whole) { offset = float(std::round(offset + delta)); return; }
      if(!side) return;
      const double low = offset, high = low + size;
      double moved_low = low, moved_high = high;
      if(side < 0) moved_low = std::round(low + delta);
      else moved_high = std::round(high + delta);
      if(both) (side < 0 ? moved_high : moved_low) = side < 0 ? high + (low - moved_low) : low - (moved_high - high);
      if(moved_high - moved_low < 1) {
        // The opposite side is the one that stays; with both, the middle is.
        if(both) { moved_low = std::floor((low + high) * .5); moved_high = moved_low + 1; }
        else if(side < 0) moved_low = moved_high - 1;
        else moved_high = moved_low + 1;
      }
      offset = float(moved_low);
      size = float(moved_high - moved_low);
    };
    axis(handle.x, dx, box.offset_x, box.width);
    axis(handle.y, dy, box.offset_y, box.height);
    return box;
  }

  /// @brief Drag handles on the edges and corners of a box collider. Its inside moves it.
  class BoxGizmo2D {
  public:
    /// @brief One frame of pointer input. Tests pass it directly.
    struct Input {
      /// Pointer on screen, and in world pixels of the scene.
      ImVec2 mouse{};
      double x = 0, y = 0;
      /// Left button held, pressed this frame, released this frame.
      bool down = false, pressed = false, released = false;
      /// Both is Ctrl, cancel is Escape or a lost focus, hovered is the pointer over the canvas.
      bool both = false, cancel = false, hovered = true;
    };
    /// @brief What happened this frame.
    struct Result {
      /// The drag ended with the button; it was cancelled; the handles own the mouse.
      bool committed = false, cancelled = false, captured = false;
    };
    /// @brief Runs the handles for one frame, without drawing.
    /// @param object Entity whose box is edited.
    /// @param revision Changes with the document; a change during a drag cancels it.
    /// @param box The box as saved; empty when there is nothing to edit, which cancels a drag.
    /// @param entity_x Entity position in world pixels.
    /// @param entity_y Entity position in world pixels.
    /// @param project Screen positions.
    /// @param input This frame's pointer input.
    /// @return What happened.
    Result update(uint32_t object, uint64_t revision, const std::optional<sdk::BoxCollider2D> &box, double entity_x,
                  double entity_y, const CanvasProjection &project, const Input &input) {
      Result result;
      hovered_ = false;
      if(dragging_) {
        result.captured = true;
        if(!box || input.cancel || object != object_ || revision != revision_ || (!input.down && !input.released)) {
          dragging_ = false;
          wait_for_release_ = input.down;
          result.cancelled = true;
          return result;
        }
        preview_ = drag_box(start_, handle_, input.x - from_x_, input.y - from_y_, input.both);
        if(!input.down) { dragging_ = false; result.committed = true; }
        return result;
      }
      if(wait_for_release_) {
        result.captured = true;
        wait_for_release_ = input.down;
        return result;
      }
      if(!box || !input.hovered) return result;
      const double left = entity_x + box->offset_x, top = entity_y + box->offset_y, width = box->width, height = box->height;
      // Handles of a small box shrink, so that its inside can still be grabbed.
      const ImVec2 a = project(left, top), b = project(left + width, top), c = project(left, top + height);
      const float reach = std::min(8.f, std::min(std::hypot(b.x - a.x, b.y - a.y), std::hypot(c.x - a.x, c.y - a.y)) * .3f + 2);
      float closest = reach * reach;
      for(const auto handle : handles) {
        const ImVec2 at = project(left + width * (handle.x + 1) * .5, top + height * (handle.y + 1) * .5);
        const float x = input.mouse.x - at.x, y = input.mouse.y - at.y;
        if(x * x + y * y > closest) continue;
        closest = x * x + y * y;
        handle_ = handle;
        hovered_ = true;
      }
      if(!hovered_ && input.x >= left && input.x < left + width && input.y >= top && input.y < top + height) {
        handle_ = {};
        hovered_ = true;
      }
      if(!hovered_) return result;
      result.captured = true;
      if(!input.pressed) return result;
      dragging_ = true;
      object_ = object;
      revision_ = revision;
      start_ = preview_ = *box;
      from_x_ = input.x;
      from_y_ = input.y;
      return result;
    }
    /// @brief Reports whether a drag is running.
    bool dragging() const { return dragging_; }
    /// @brief Reports whether the pointer is over a handle or the box.
    bool hovered() const { return hovered_; }
    /// @brief The part under the pointer or being dragged.
    BoxHandle2D handle() const { return handle_; }
    /// @brief The box when the last drag began, and as dragged.
    const sdk::BoxCollider2D &start() const { return start_; }
    const sdk::BoxCollider2D &preview() const { return preview_; }
    /// @brief The corners and edge middles of a box.
    static constexpr std::array<BoxHandle2D, 8> handles{{{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}}};

  private:
    BoxHandle2D handle_{};
    sdk::BoxCollider2D start_{}, preview_{};
    double from_x_ = 0, from_y_ = 0;
    uint32_t object_ = 0;
    uint64_t revision_ = 0;
    bool dragging_ = false, hovered_ = false, wait_for_release_ = false;
  };
}
