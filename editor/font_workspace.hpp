#pragma once

#include "font_asset.hpp"
#include "preview_image.hpp"
#include <imgui.h>

namespace editor {
  /// @brief Renders a font's 96 ASCII glyphs into a texture atlas for draw_font_text().
  /// @param renderer Renderer that owns the texture.
  /// @param font Font to rasterize.
  /// @param atlas Receives the texture; left empty on failure.
  /// @return An SDL error message, or an empty string on success.
  std::string build_font_atlas(SDL_Renderer *renderer, const blit::Font &font, PreviewImage &atlas);
  /// @brief Draws text with a font atlas, matching how the game's Surface::text lays it out.
  ///
  /// Uses ASCII byte mapping, variable advances and whole-pixel alignment per line. Glyphs outside the draw list's clip
  /// rectangle are skipped.
  /// @param draw Target draw list.
  /// @param atlas Texture from build_font_atlas() for the same font.
  /// @param font Font metrics.
  /// @param text Text to draw; '\n' starts a new line.
  /// @param origin Screen position of the text box's top-left corner.
  /// @param scale Screen pixels per font pixel.
  /// @param color Tint for every glyph.
  /// @param centered Centre each line within `width`, and all lines within `height`.
  /// @param width Box width in font pixels; used only when centered.
  /// @param height Box height in font pixels; used only when centered.
  void draw_font_text(ImDrawList &draw, SDL_Texture *atlas, const blit::Font &font, std::string_view text,
                      ImVec2 origin, float scale, ImU32 color, bool centered = false, int width = 0, int height = 0);

  /// @brief The Fonts panel preview of one project font, with editable sample text.
  class FontPreview {
  public:
    /// @brief Reloads the font on the next draw, after its file changed.
    void invalidate() { needs_load_ = true; }
    /// @brief Draws the preview, loading the font first if needed. A load error is shown instead of the preview.
    /// @param renderer Renderer for the atlas texture.
    /// @param root Project root.
    /// @param path Project-relative font path.
    void draw(SDL_Renderer *renderer, const std::filesystem::path &root, std::string_view path);
  private:
    sdk::FontAsset asset_;
    PreviewImage atlas_;
    std::string sample_ = "Hello, 32blit!\n0123456789 !?";
    std::string error_;
    bool needs_load_ = true;
  };

  /// @brief Settings for converting a PNG glyph sheet into a .font file.
  struct FontSheet {
    /// Decoded sheet; empty until the user picks a PNG.
    PngPixels image;
    /// Width and height of one glyph cell, in pixels (1-255).
    int frame[2] = {8, 8};
    /// Horizontal and vertical gap between cells, in pixels. The sheet has no outer margin.
    int gap[2] = {0, 0};
    /// Extra pixels after each glyph, and between lines.
    int glyph_spacing = 0, line_spacing = 1;

    /// @brief Checks that the settings fit the sheet and give at least the 96 ASCII glyphs.
    /// @param columns Receives the number of cell columns when valid.
    /// @param rows Receives the number of cell rows when valid.
    /// @return A message for the user, or nullptr when the sheet is valid.
    const char *validate(int &columns, int &rows) const;
    /// @brief Packs the sheet's first 96 cells into .font bytes.
    /// @return The file bytes.
    /// @throws std::runtime_error With validate()'s message when the settings are invalid.
    std::vector<uint8_t> pack() const;
  };
}
