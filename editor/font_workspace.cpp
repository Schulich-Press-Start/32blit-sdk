#include "font_workspace.hpp"
#include "text_lines.hpp"
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <utility>

namespace editor {
  namespace {
    constexpr int first_glyph = 32, glyph_count = 96;
    constexpr int atlas_columns = 12, atlas_rows = (glyph_count + atlas_columns - 1) / atlas_columns;

    void draw_glyph(ImDrawList &draw, SDL_Texture *atlas, int glyph, ImVec2 min, ImVec2 max, ImU32 color) {
      const int col = glyph % atlas_columns, row = glyph / atlas_columns;
      draw.AddImage(reinterpret_cast<ImTextureID>(atlas), min, max,
                    {float(col) / atlas_columns, float(row) / atlas_rows},
                    {float(col + 1) / atlas_columns, float(row + 1) / atlas_rows}, color);
    }

    void draw_grid(const blit::Font &font, SDL_Texture *atlas) {
      const float available = ImGui::GetContentRegionAvail().x;
      if(available < 2.f) return;
      const float padding = ImGui::GetStyle().FramePadding.x;
      const float label_height = ImGui::GetTextLineHeight();
      const float glyph_height = label_height * 2.5f;
      const float preferred_width = ImGui::CalcTextSize("127: DEL").x + 2 * padding + 2;
      const int columns = std::clamp(static_cast<int>(available / preferred_width), 1, atlas_columns);
      const int rows = (glyph_count + columns - 1) / columns;
      const float cell_width = std::min(available / columns, preferred_width + 2 * padding);
      const float cell_height = glyph_height + label_height + 2 * padding + 2;
      const float fit = std::min(std::max(1.f, cell_width - 2 * padding - 2) / font.char_w, glyph_height / font.char_h);
      const float scale = fit < 1.f ? fit : std::min(3.f, std::floor(fit));
      const auto origin = ImGui::GetCursorScreenPos();
      ImGui::Dummy({columns * cell_width, rows * cell_height});
      const auto mouse = ImGui::GetIO().MousePos;
      const bool hovering = ImGui::IsItemHovered();
      auto &draw = *ImGui::GetWindowDrawList();
      const auto fg = ImGui::GetColorU32(ImGuiCol_Text), bg = ImGui::GetColorU32(ImGuiCol_FrameBg);
      for(int glyph = 0; glyph < glyph_count; ++glyph) {
        const ImVec2 min{origin.x + (glyph % columns) * cell_width, origin.y + (glyph / columns) * cell_height};
        const ImVec2 max{min.x + cell_width - 2, min.y + cell_height - 2};
        if(max.y <= draw.GetClipRectMin().y || min.y >= draw.GetClipRectMax().y) continue;
        const float w = scale * font.char_w, h = scale * font.char_h;
        const ImVec2 ink{std::floor((min.x + max.x - w) / 2),
                         std::floor(min.y + padding + (glyph_height - h) / 2)};
        draw.AddRectFilled(min, max, bg);
        draw_glyph(draw, atlas, glyph, ink, {ink.x + w, ink.y + h}, fg);
        char label[16];
        const int code = glyph + first_glyph;
        if(code == 32 || code == 127) std::snprintf(label, sizeof(label), "%d: %s", code, code == 32 ? "SPC" : "DEL");
        else std::snprintf(label, sizeof(label), "%d: %c", code, code);
        draw.AddText({min.x + padding, min.y + padding + glyph_height}, fg, label);
        if(hovering && mouse.x >= min.x && mouse.x < max.x && mouse.y >= min.y && mouse.y < max.y)
          ImGui::SetTooltip("ASCII %d (0x%02X) | Advance: %u px", code, static_cast<unsigned>(code),
                            static_cast<unsigned>(font.char_w_variable[glyph]));
      }
    }
  }

  std::string build_font_atlas(SDL_Renderer *renderer, const blit::Font &font, PreviewImage &atlas) {
    const int width = font.char_w * atlas_columns, height = font.char_h * atlas_rows;
    decltype(atlas.texture) texture(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32,
      SDL_TEXTUREACCESS_STREAMING, width, height));
    if(!texture || SDL_SetTextureBlendMode(texture.get(), SDL_BLENDMODE_BLEND) != 0 ||
       SDL_SetTextureScaleMode(texture.get(), SDL_ScaleModeNearest) != 0) return SDL_GetError();
    void *pixels;
    int pitch;
    if(SDL_LockTexture(texture.get(), nullptr, &pixels, &pitch) != 0) return SDL_GetError();
    const int column_bytes = (font.char_h + 7) / 8;
    for(int glyph = 0; glyph < glyph_count; ++glyph) {
      const auto *bitmap = font.data + glyph * font.char_w * column_bytes;
      const int left = (glyph % atlas_columns) * font.char_w;
      const int top = (glyph / atlas_columns) * font.char_h;
      for(int y = 0; y < font.char_h; ++y) {
        auto *dest = static_cast<uint8_t *>(pixels) + (top + y) * pitch + left * 4;
        for(int x = 0; x < font.char_w; ++x, dest += 4) {
          dest[0] = dest[1] = dest[2] = 255;
          dest[3] = bitmap[x * column_bytes + y / 8] & (1 << (y & 7)) ? 255 : 0;
        }
      }
    }
    SDL_UnlockTexture(texture.get());
    atlas.texture = std::move(texture);
    atlas.width = width;
    atlas.height = height;
    return {};
  }

  void draw_font_text(ImDrawList &draw, SDL_Texture *atlas, const blit::Font &font, std::string_view text,
                      ImVec2 origin, float scale, ImU32 color, bool centered, int width, int height) {
    // Match Surface::text: ASCII byte mapping, variable advances and integer alignment per line.
    using sdk::detail::glyph_index;
    const int line_height = font.char_h + font.spacing_y;
    const int text_height = centered ? (1 + static_cast<int>(std::count(text.begin(), text.end(), '\n'))) * line_height : 0;
    const auto min = draw.GetClipRectMin(), max = draw.GetClipRectMax();
    for(int y = centered ? (height - text_height) / 2 : 0;; y += line_height) {
      const float top = origin.y + y * scale, bottom = origin.y + (y + font.char_h) * scale;
      if(top >= max.y) break;
      const auto newline = text.find('\n');
      const auto line = text.substr(0, newline);
      if(bottom > min.y) {
        int advance = 0;
        if(centered) for(const auto c : line) advance += font.char_w_variable[glyph_index(c)];
        int x = centered ? (width - advance) / 2 : 0;
        // Surface::text draws a space glyph at a newline before moving to the next line.
        const auto count = line.size() + (newline != text.npos);
        for(std::size_t i = 0; i < count; ++i) {
          const float left = origin.x + x * scale, right = origin.x + (x + font.char_w) * scale;
          if(left >= max.x) break;
          const int index = i < line.size() ? glyph_index(line[i]) : 0;
          if(right > min.x) draw_glyph(draw, atlas, index, {left, top}, {right, bottom}, color);
          x += font.char_w_variable[index];
        }
      }
      if(newline == text.npos) break;
      text.remove_prefix(newline + 1);
    }
  }

  void FontPreview::draw(SDL_Renderer *renderer, const std::filesystem::path &root, std::string_view path) {
    if(needs_load_) {
      needs_load_ = false;
      atlas_ = {};
      if(asset_.load_project(root, path, &error_)) error_ = build_font_atlas(renderer, asset_.font(), atlas_);
      else asset_ = {};
    }
    if(!atlas_.texture) {
      ImGui::TextWrapped("Cannot preview font: %s", error_.c_str());
      return;
    }
    const auto font = asset_.font();
    ImGui::TextDisabled("%u x %u px cells | Line spacing: %u px", static_cast<unsigned>(font.char_w),
                        static_cast<unsigned>(font.char_h), static_cast<unsigned>(font.spacing_y));
    ImGui::TextUnformatted("Sample text");
    ImGui::InputTextMultiline("##sample text", &sample_, {-1.f, 3 * ImGui::GetTextLineHeightWithSpacing()});
    const auto origin = ImGui::GetCursorScreenPos();
    const auto padding = ImGui::GetStyle().FramePadding;
    const float width = std::max(1.f, ImGui::GetContentRegionAvail().x);
    const float scale = std::clamp(std::floor(28.f / font.char_h), .25f, 3.f);
    const auto lines = 1 + std::count(sample_.begin(), sample_.end(), '\n');
    const ImVec2 end{origin.x + width, origin.y + lines * (font.char_h + font.spacing_y) * scale + 2 * padding.y};
    ImGui::Dummy({width, end.y - origin.y});
    auto &draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(origin, end, ImGui::GetColorU32(ImGuiCol_FrameBg));
    if(width > 2 * padding.x) {
      draw.PushClipRect(origin, end, true);
      draw_font_text(draw, atlas_.texture.get(), font, sample_, {origin.x + padding.x, origin.y + padding.y}, scale,
                     ImGui::GetColorU32(ImGuiCol_Text));
      draw.PopClipRect();
    }
    ImGui::TextUnformatted("Glyphs (ASCII 32-127)");
    draw_grid(font, atlas_.texture.get());
  }

  const char *FontSheet::validate(int &columns, int &rows) const {
    if(!image.pixels) return "Choose a project PNG sheet.";
    if(frame[0] < 1 || frame[0] > 255 || frame[1] < 1 || frame[1] > 255)
      return "Frame dimensions must be 1-255 pixels.";
    if(gap[0] < 0 || gap[0] > 2048 || gap[1] < 0 || gap[1] > 2048)
      return "Sheet gaps must be 0-2048 pixels.";
    if(glyph_spacing < 0 || glyph_spacing > 255 - frame[0])
      return "Frame width plus glyph spacing must fit in 255 pixels.";
    if(line_spacing < 0 || line_spacing > 255) return "Line spacing must be 0-255 pixels.";
    const int pitch_x = frame[0] + gap[0], pitch_y = frame[1] + gap[1];
    // No outer margins: N cells consume N widths and N-1 gaps.
    columns = (image.width + gap[0]) / pitch_x;
    rows = (image.height + gap[1]) / pitch_y;
    if(!columns || !rows || (image.width + gap[0]) % pitch_x || (image.height + gap[1]) % pitch_y)
      return "Frames and gaps must fit the sheet exactly, with no outer margins.";
    if(columns * rows < glyph_count) return "The sheet needs at least 96 cells for ASCII 32-127.";
    return nullptr;
  }

  std::vector<uint8_t> FontSheet::pack() const {
    int columns, rows;
    if(const auto *error = validate(columns, rows)) throw std::runtime_error(error);
    const int column_bytes = (frame[1] + 7) / 8, glyph_bytes = frame[0] * column_bytes;
    constexpr uint8_t header[] = {'F', 'O', 'N', 'T', glyph_count};
    constexpr int header_size = 8;
    std::vector<uint8_t> bytes(header_size + glyph_count + glyph_count * glyph_bytes);
    std::copy_n(header, sizeof(header), bytes.data());
    bytes[5] = static_cast<uint8_t>(frame[0]);
    bytes[6] = static_cast<uint8_t>(frame[1]);
    bytes[7] = static_cast<uint8_t>(line_spacing);
    std::fill_n(bytes.data() + header_size, glyph_count, static_cast<uint8_t>(frame[0] + glyph_spacing));
    const int pitch_x = frame[0] + gap[0], pitch_y = frame[1] + gap[1];
    auto *bitmap = bytes.data() + header_size + glyph_count;
    for(int glyph = 0; glyph < glyph_count; ++glyph, bitmap += glyph_bytes) {
      const int left = (glyph % columns) * pitch_x, top = (glyph / columns) * pitch_y;
      for(int y = 0; y < frame[1]; ++y) {
        const auto *rgba = image.pixels.get() + 4 * ((top + y) * image.width + left);
        for(int x = 0; x < frame[0]; ++x, rgba += 4)
          if(rgba[3] >= 128) bitmap[x * column_bytes + y / 8] |= static_cast<uint8_t>(1u << (y & 7));
      }
    }
    return bytes;
  }
}
