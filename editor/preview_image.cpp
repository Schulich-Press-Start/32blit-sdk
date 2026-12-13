#include "preview_image.hpp"

#ifdef __EMSCRIPTEN__
#define STB_IMAGE_IMPLEMENTATION
#endif
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 2048
#include <stb_image.h>

#include <charconv>
#include <limits>

namespace editor {
  void PngPixels::Deleter::operator()(uint8_t *pixels) const { stbi_image_free(pixels); }

  std::string PngPixels::decode(const std::vector<uint8_t> &bytes) {
    *this = {};
    if(bytes.empty() || bytes.size() > std::numeric_limits<int>::max()) return "Invalid PNG data.";
    int w, h;
    pixels.reset(stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &w, &h, nullptr, 4));
    if(!pixels) return "Cannot decode PNG.";
    width = w;
    height = h;
    return {};
  }

  std::string PreviewImage::load_png(SDL_Renderer *renderer, const std::vector<uint8_t> &bytes, std::string_view transparent) {
    *this = {};
    PngPixels png;
    if(auto error = png.decode(bytes); !error.empty()) return error;
    const int w = png.width, h = png.height;
    auto *pixels = png.pixels.get();
    if(!transparent.empty()) {
      unsigned rgb = 0;
      const auto end = transparent.data() + transparent.size();
      const auto result = std::from_chars(transparent.data(), end, rgb, 16);
      if(transparent.size() != 6 || result.ec != std::errc{} || result.ptr != end)
        return "Invalid image transparency color.";
      for(auto *p = pixels, *last = p + 4 * w * h; p != last; p += 4)
        if(((unsigned(p[0]) << 16) | (unsigned(p[1]) << 8) | p[2]) == rgb) p[3] = 0;
    }
    return load_rgba(renderer,pixels,w,h);
  }

  std::string PreviewImage::load_rgba(SDL_Renderer *renderer,const uint8_t *pixels,int w,int h) {
    *this={};
    decltype(texture) output(SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, w, h));
    if(!output || SDL_UpdateTexture(output.get(), nullptr, pixels, w * 4) != 0 ||
       SDL_SetTextureBlendMode(output.get(), SDL_BLENDMODE_BLEND) != 0 ||
       SDL_SetTextureScaleMode(output.get(), SDL_ScaleModeNearest) != 0) return SDL_GetError();
    texture = std::move(output);
    width = w;
    height = h;
    return {};
  }
}
