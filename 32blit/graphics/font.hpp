#pragma once

#include <cstdint>

namespace blit {
  /// @brief A 1-bit bitmap font for Surface::text(). Glyphs cover the printable ASCII range.
  ///
  /// The SDK provides minimal_font, fat_font and outline_font. Fonts packed by the asset tools load with the
  /// one-argument constructor. A Font only points at its data; the data must outlive it.
  struct Font {
    /// @brief Create a font from separate glyph and width tables.
    /// @param data Glyph bitmaps, packed 1 bit per pixel.
    /// @param char_w_variable Width of each glyph for variable-width text, or nullptr.
    /// @param char_w Fixed glyph width in pixels.
    /// @param char_h Glyph height in pixels.
    /// @param spacing_y Extra pixels between lines.
    constexpr Font(const uint8_t *data, const uint8_t *char_w_variable, uint8_t char_w, uint8_t char_h, uint8_t spacing_y = 1)
      : data(data), char_w(char_w), char_h(char_h), spacing_y(spacing_y), char_w_variable(char_w_variable) {}
    
    /// Create a font from a packed font asset
    constexpr Font(const uint8_t *data) : data(data + 8 + data[4]), char_w(data[5]), char_h(data[6]), spacing_y(data[7]), char_w_variable(data + 8) {}

    /// Character data (packed 1 bit per pixel)
    const uint8_t *data;

    /// Fixed character width in pixels
    uint8_t char_w;
    /// Character height in pixels
    uint8_t char_h;

    /// Extra line spacing
    uint8_t spacing_y;

    /// Individual character widths
    const uint8_t *char_w_variable;
  };

  /// @brief Outlined glyphs in a 6x8 pixel cell.
  extern const Font outline_font;
  /// @brief Bold glyphs in a 6x8 pixel cell.
  extern const Font fat_font;
  /// @brief Thin glyphs in a 6x8 pixel cell; the font the SDK's own overlays and menus use.
  extern const Font minimal_font;
}
