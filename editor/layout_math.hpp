#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

/// @file layout_math.hpp
/// Pure sizing and drag arithmetic used by the editor's ImGui widgets. Kept free of ImGui so the rules can be unit
/// tested directly.

namespace editor {
  /// @brief Size of the first pane when a split of `total` pixels is set to `ratio`.
  ///
  /// Each requested minimum is capped at 40% of `total`, so both panes stay visible in small regions. `ratio` is
  /// clamped to [0.05, 0.95], and the result is floored to whole pixels.
  ///
  /// @param total Pixels available to both panes after the divider.
  /// @param ratio Requested share of `total` for the first pane.
  /// @param min_first Requested minimum size of the first pane, in pixels.
  /// @param min_second Requested minimum size of the second pane, in pixels.
  /// @return Pixel size of the first pane. The second pane gets `total - result`.
  inline float split_first_extent(float total, float ratio, float min_first, float min_second) {
    const float capped_first = std::min(total * 0.4f, std::max(0.0f, min_first));
    const float capped_second = std::min(total * 0.4f, std::max(0.0f, min_second));
    return std::clamp(std::floor(total * std::clamp(ratio, 0.05f, 0.95f)), capped_first,
                      std::max(capped_first, total - capped_second));
  }

  /// @brief Width of a filter box sized to its text.
  ///
  /// The box is the text, its horizontal frame padding on both sides, and `2 * font_size` of room. It never grows
  /// past `available`, which is the space left on the row.
  ///
  /// @param text_width Width of the text being shown, in pixels.
  /// @param frame_padding_x Horizontal frame padding of one side, in pixels.
  /// @param font_size Current font size, in pixels.
  /// @param available Remaining width on the row, in pixels.
  /// @return Width of the box in pixels, never negative.
  inline float filter_box_width(float text_width, float frame_padding_x, float font_size, float available) {
    return std::min(text_width + frame_padding_x * 2.0f + font_size * 2.0f, std::max(0.0f, available));
  }

  /// @brief New value of a dragged numeric box.
  ///
  /// The drag offset is applied to `origin`, the value captured when the drag began. Because the origin is fixed, the
  /// result never accumulates per-frame error. The value is clamped to [minimum, maximum] and, for integer types,
  /// rounded to the nearest whole number.
  ///
  /// @param origin Value at the start of the drag.
  /// @param delta_pixels Horizontal mouse movement since the drag began, in pixels.
  /// @param speed Value change per pixel.
  /// @param minimum Smallest allowed value.
  /// @param maximum Largest allowed value.
  /// @param integer True for integer field types, which round to whole numbers.
  /// @return The new value.
  inline double drag_value(double origin, double delta_pixels, double speed, double minimum, double maximum, bool integer) {
    const double next = std::clamp(origin + delta_pixels * speed, minimum, maximum);
    return integer ? std::round(next) : next;
  }

  /// @brief First and last pixel centre of a centred span, such as one axis of a drawn glyph.
  struct PixelSpan { float first, last; };

  /// @brief A span of about `length` whole pixels centred on the middle of [lo, hi).
  ///
  /// The span is placed symmetrically about the range's exact midpoint. Its length takes the parity that puts both
  /// ends on pixel centres (even when the midpoint falls between pixels, odd when it falls on one), so the drawn
  /// span stays crisp and has the same margin on both sides, also when the range is not pixel-aligned.
  ///
  /// @param lo Start of the range.
  /// @param hi End of the range.
  /// @param length Requested span length, in pixels.
  /// @return Centres of the span's first and last pixels.
  inline PixelSpan centered_pixel_span(float lo, float hi, float length) {
    const float middle = (lo + hi) * 0.5f, fraction = middle - std::floor(middle);
    const bool between_pixels = fraction < 0.25f || fraction >= 0.75f;
    float n = std::floor(length);
    if((std::fmod(n, 2.0f) == 0.0f) != between_pixels) n += 1.0f;
    return {middle - (n - 1.0f) * 0.5f, middle + (n - 1.0f) * 0.5f};
  }

  /// @brief Default zoom of an image atlas: the largest whole step that fits the panel width.
  ///
  /// The result is never below the step that makes the smallest cell side at least `readable_px` on screen (a
  /// comfortable click target), and stays within [1, max_zoom].
  ///
  /// @param available Panel width in pixels.
  /// @param atlas_width Atlas width in source pixels.
  /// @param smallest_cell Smaller side of one cell in source pixels.
  /// @param readable_px Smallest comfortable cell size on screen, in pixels.
  /// @param max_zoom Largest zoom step.
  /// @return Zoom step from 1 to max_zoom.
  inline int fitted_atlas_zoom(float available, float atlas_width, float smallest_cell, float readable_px, int max_zoom) {
    const int fits = atlas_width > 0 ? int(available / atlas_width) : max_zoom;
    const int readable = smallest_cell > 0 ? int(std::ceil(readable_px / smallest_cell)) : 1;
    return std::clamp(std::max(fits, readable), 1, max_zoom);
  }

  /// @brief Width of the label column when a field's label and value share one row.
  ///
  /// @param available Width of the whole row, in pixels.
  /// @param label_width Label width plus the space after it, in pixels.
  /// @param font_size Current font size, in pixels.
  /// @return Distance from the row's start to the value, the same for every label that fits, or 0 when the value goes
  ///   under the label because the pane is narrow or the label is long.
  inline float label_column_width(float available, float label_width, float font_size) {
    const float column = std::min(std::floor(available * 0.42f), font_size * 12.0f);
    return available >= font_size * 20.0f && label_width <= column ? column : 0.0f;
  }

  /// @brief A point on screen, in pixels.
  struct ScreenPoint { float x, y; };

  /// @brief A rectangle on screen, in pixels: top-left corner, then bottom-right corner.
  struct ScreenRect { float x0, y0, x1, y1; };

  /// @brief Top-left corner of a tooltip that leaves the described item and its neighbours visible.
  ///
  /// In a pane no wider than half the screen, such as the inspector or a popup, the tooltip goes beside the pane.
  /// Otherwise it goes under the item, or above it when there is no room below.
  ///
  /// @param item The described item.
  /// @param pane The window the item is in.
  /// @param size Tooltip size.
  /// @param screen Usable screen area; the tooltip stays inside it when it fits at all.
  /// @param gap Space left between the tooltip and the pane or item.
  /// @return The tooltip's top-left corner.
  inline ScreenPoint tooltip_position(ScreenRect item, ScreenRect pane, ScreenPoint size, ScreenRect screen, float gap) {
    const auto fit = [](float value, float low, float high) { return std::max(low, std::min(value, high)); };
    const float x = fit(item.x0, screen.x0, screen.x1 - size.x), y = fit(item.y0, screen.y0, screen.y1 - size.y);
    if(pane.x1 - pane.x0 <= (screen.x1 - screen.x0) * 0.5f) {
      if(pane.x0 - gap - size.x >= screen.x0) return {pane.x0 - gap - size.x, y};
      if(pane.x1 + gap + size.x <= screen.x1) return {pane.x1 + gap, y};
    }
    if(item.y1 + gap + size.y <= screen.y1) return {x, item.y1 + gap};
    return {x, std::max(screen.y0, item.y0 - gap - size.y)};
  }

  /// @brief Shortens text in the middle with "...", keeping the longest start and end that fit.
  ///
  /// Two thirds of the kept text come from the end, where a path has its file name. UTF-8 characters stay whole.
  ///
  /// @tparam Fits Callable taking a std::string_view and returning whether it fits.
  /// @param text Text that does not fit as it is.
  /// @param fits Measures a candidate.
  /// @return The shortened text; "..." when nothing more fits.
  template <class Fits> std::string shorten_middle(std::string_view text, Fits &&fits) {
    const auto continues = [&](size_t i) { return i < text.size() && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80; };
    const auto keeping = [&](size_t kept) {
      size_t head = kept / 3, tail = text.size() - (kept - head);
      while(head > 0 && continues(head)) --head;
      while(continues(tail)) ++tail;
      std::string shortened(text.substr(0, head));
      shortened.append("...").append(text.substr(tail));
      return shortened;
    };
    size_t low = 0, high = text.size();
    while(low + 1 < high) {
      const size_t middle = low + (high - low) / 2;
      (fits(std::string_view(keeping(middle))) ? low : high) = middle;
    }
    return keeping(low);
  }
}
