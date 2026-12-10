#pragma once

#include <SDL.h>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  /// @brief A decoded PNG as 8-bit RGBA pixels.
  struct PngPixels {
    /// @brief Decodes PNG bytes, replacing any previous image.
    /// @param bytes Whole PNG file.
    /// @return A message for the user, or an empty string on success. On failure the image is empty.
    std::string decode(const std::vector<uint8_t> &bytes);

    /// Frees pixels allocated by the PNG decoder.
    struct Deleter { void operator()(uint8_t *pixels) const; };
    /// width * height RGBA pixels, row by row; null when nothing is decoded.
    std::unique_ptr<uint8_t, Deleter> pixels;
    /// Image size in pixels.
    int width = 0, height = 0;
  };

  /// @brief A texture shown in a preview panel, with nearest-neighbour scaling so pixel art stays sharp.
  struct PreviewImage {
    /// @brief Decodes a PNG into a new texture, replacing any previous one.
    /// @param renderer Renderer that owns the texture.
    /// @param bytes Whole PNG file.
    /// @param transparent Optional "RRGGBB" hex colour drawn as fully transparent.
    /// @return A message for the user, or an empty string on success. On failure no texture is kept.
    std::string load_png(SDL_Renderer *renderer, const std::vector<uint8_t> &bytes, std::string_view transparent = {});
    /// @brief Uploads RGBA pixels into a new texture, replacing any previous one.
    /// @param renderer Renderer that owns the texture.
    /// @param pixels width * height RGBA pixels; only read during the call.
    /// @param width Width in pixels.
    /// @param height Height in pixels.
    /// @return An SDL error message, or an empty string on success. On failure no texture is kept.
    std::string load_rgba(SDL_Renderer *renderer,const uint8_t *pixels,int width,int height);

    /// Destroys the texture.
    struct TextureDeleter { void operator()(SDL_Texture *texture) const { SDL_DestroyTexture(texture); } };
    /// The texture, or null when nothing is loaded.
    std::unique_ptr<SDL_Texture, TextureDeleter> texture;
    /// Texture size in pixels.
    int width = 0, height = 0;
  };
}
