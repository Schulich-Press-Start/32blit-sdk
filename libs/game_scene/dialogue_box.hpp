#pragma once

#include <cstddef>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "graphics/font.hpp"
#include "types/rect.hpp"

namespace blit { struct Pen; struct Surface; }

namespace sdk {
  /// @brief A screen-space text box. The game owns the panel, input, and any dialogue rules.
  class DialogueBox {
  public:
    /// @brief What advance() did: nothing (no dialogue open), showed the next page, or closed the box.
    enum class AdvanceResult { inactive, next_page, finished };

    /// @brief Copy and lay out the pages, starting at the first one. Bounds describe the text area.
    /// Each supplied page starts a new display page, and long pages may span several.
    /// Font glyph tables must remain valid while open. Invalid input leaves any open dialogue intact.
    /// @param bounds Text area in screen pixels.
    /// @param font Font for the text.
    /// @param pages Page texts; copied.
    /// @return false for empty bounds, no pages, an unusable font or text that cannot be laid out.
    bool open(const blit::Rect &bounds, const blit::Font &font, std::initializer_list<std::string_view> pages);
    /// @brief The same, from a vector of pages.
    /// @param bounds Text area in screen pixels.
    /// @param font Font for the text.
    /// @param pages Page texts; copied.
    /// @return false for invalid input.
    bool open(const blit::Rect &bounds, const blit::Font &font, const std::vector<std::string_view> &pages);

    /// @brief Test whether a dialogue is open.
    /// @return true from a successful open() until the last page is advanced or close() is called.
    bool active() const;
    /// @brief Call once per advance press. Advancing past the last page closes the box and returns finished.
    /// @return What the press did.
    AdvanceResult advance();
    /// @brief Close the box immediately, discarding the remaining pages.
    void close();

    /// @brief Draw the current page within the text bounds, surface bounds, and existing clip.
    /// @param surface The surface to draw on.
    /// @param pen Text colour.
    void draw(blit::Surface &surface, const blit::Pen &pen) const;

  private:
    bool open(const blit::Rect &bounds, const blit::Font &font, const std::string_view *pages, std::size_t count);

    struct Layout {
      std::string text;
      // Byte offset after each line in text.
      std::vector<std::size_t> line_ends;
      // Line index after each page.
      std::vector<std::size_t> page_ends;
    };

    Layout layout_;
    blit::Rect bounds_;
    blit::Font font_{nullptr, nullptr, 0, 0};
    std::size_t page_ = 0;
  };
}
