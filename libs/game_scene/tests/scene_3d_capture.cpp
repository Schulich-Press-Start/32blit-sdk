// Loads a project's scene through the SDK's own loaders, renders one frame and writes it as a PPM image.
#include "scene_3d.hpp"
#include "project_assets.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"
#include "graphics/surface.hpp"

#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {
  struct Sources {
    std::shared_ptr<sdk::ProjectAssets> assets;
    std::vector<std::shared_ptr<const std::string>> texts;
    static bool read(void *context, std::string_view path, std::string_view &text) {
      auto &self = *static_cast<Sources *>(context);
      try {
        self.texts.push_back(self.assets->text(path));
      } catch(const sdk::ProjectAssetError &) { return false; }
      text = *self.texts.back();
      return true;
    }
  };

  int fail(const char *step, const char *message) {
    std::fprintf(stderr, "scene_3d_capture: %s: %s\n", step, message);
    return 1;
  }
}

int main(int argc, char **argv) {
  if(argc != 4) return fail("usage", "scene_3d_capture PROJECT_DIR SCENE OUTPUT.ppm");
  Sources sources{std::make_shared<sdk::ProjectAssets>(argv[1]), {}};
  sdk::SceneDocument document{{256, 2048, 8192, 16}};
  sdk::SceneError error;
  if(!sdk::read_scene_file(document, argv[2], {&sources, Sources::read}, error)) return fail("read", error.message);
  sdk::Scene3D scene;
  if(!scene.prepare(document, sources.assets, error)) return fail("prepare", error.message);
  scene.finish(true);

  const int width = sdk::Renderer3D::render_width(), height = sdk::Renderer3D::render_height();
  std::vector<uint16_t> pixels(size_t(width) * height);
  blit::Surface surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(width, height));
  sdk::Error3D render_error;
  if(!scene.render(surface, render_error)) return fail("render", sdk::error_text(render_error));

  std::FILE *file = std::fopen(argv[3], "wb");
  if(!file) return fail("write", argv[3]);
  std::fprintf(file, "P6\n%d %d\n255\n", width, height);
  for(const uint16_t pixel : pixels) {
    // SDK RGB565 keeps red in the low bits.
    const unsigned red = pixel & 31, green = pixel >> 5 & 63, blue = pixel >> 11;
    const uint8_t rgb[3] = {uint8_t(red << 3 | red >> 2), uint8_t(green << 2 | green >> 4), uint8_t(blue << 3 | blue >> 2)};
    std::fwrite(rgb, 1, sizeof(rgb), file);
  }
  return std::fclose(file) ? fail("write", argv[3]) : 0;
}
