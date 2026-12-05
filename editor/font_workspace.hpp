#pragma once

#include "font_asset.hpp"
#include "preview_image.hpp"
#include <imgui.h>

namespace editor {
  std::string build_font_atlas(SDL_Renderer *renderer, const blit::Font &font, PreviewImage &atlas);
  void draw_font_text(ImDrawList &draw, SDL_Texture *atlas, const blit::Font &font, std::string_view text,
                      ImVec2 origin, float scale, ImU32 color, bool centered = false, int width = 0, int height = 0);

  class FontPreview {
  public:
    void invalidate() { needs_load_ = true; }
    void draw(SDL_Renderer *renderer, const std::filesystem::path &root, std::string_view path);
  private:
    sdk::FontAsset asset_;
    PreviewImage atlas_;
    std::string sample_ = "Hello, 32blit!\n0123456789 !?";
    std::string error_;
    bool needs_load_ = true;
  };

  struct FontSheet {
    PngPixels image;
    int frame[2] = {8, 8};
    int gap[2] = {0, 0};
    int glyph_spacing = 0, line_spacing = 1;

    const char *validate(int &columns, int &rows) const;
    std::vector<uint8_t> pack() const;
  };
}
