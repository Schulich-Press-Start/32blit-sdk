#include "../three_d_variant.hpp"
#include "../../libs/game_scene/project_assets.hpp"
#include "check.hpp"

#include <graphics/surface.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <vector>

namespace {
  using editor::test::TemporaryFolder;

  // A red quad facing a camera five metres away, lit from the front.
  constexpr const char *scene_text =
    "scene 1 Variants\n"
    "entity quad\n  Transform3D\n  MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
    "entity camera\n  Transform3D z=5\n  Camera3D far_plane=20\n"
    "entity sun\n  Transform3D\n  Light3D intensity=1\n";

  void put(const std::filesystem::path &path, const char *text) {
    std::ofstream stream(path, std::ios::binary);
    stream << text;
    stream.close();
    CHECK(bool(stream));
  }

  struct Project {
    TemporaryFolder folder{"blit-editor-variants"};
    std::shared_ptr<sdk::ProjectAssets> assets;
    sdk::SceneDocument document{sdk::SceneLimits{}};
    Project() {
      std::filesystem::create_directory(folder.root / "assets");
      put(folder.root / "assets/quad.mesh.json",
          "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],"
          "[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
      put(folder.root / "assets/red.material.json", "{\"version\":1,\"color\":[255,0,0]}");
      assets = std::make_shared<sdk::ProjectAssets>(folder.root);
      sdk::SceneError error;
      CHECK(sdk::read_scene(document, scene_text, "variants.scene", {}, error));
    }
  };

  struct Image {
    std::vector<uint16_t> pixels;
    blit::Surface surface;
    explicit Image(sdk::RenderProfile3D size)
      : pixels(size_t(size.width) * size.height),
        surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(size.width, size.height)) {}
    uint16_t at(int x, int y) const { return pixels[size_t(y) * surface.bounds.w + x]; }
  };

  bool same(sdk::RenderProfile3D a, sdk::RenderProfile3D b) { return a.width == b.width && a.height == b.height; }

  // Each size's copy reports its own compiled size, rasterizes at it, and rejects any other size's surface.
  void every_supported_size_renders_at_its_compiled_size() {
    Project project;
    for(size_t i = 0; i < sdk::render_profiles3d.size(); ++i) {
      const auto size = sdk::render_profiles3d[i];
      const auto session = editor::create_preview_session3d(size);
      CHECK(session);
      CHECK(same(session->size(), size));
      const auto scene = session->create_scene();
      sdk::SceneError error;
      CHECK(scene->prepare(project.document, project.assets, error));
      scene->finish(true);

      Image image(size);
      sdk::Error3D render_error = sdk::Error3D::InvalidConfig;
      CHECK(scene->render(image.surface, render_error, nullptr));
      CHECK(render_error == sdk::Error3D::None);
      // The quad covers the centre; a corner shows the clear colour.
      CHECK(image.at(size.width / 2, size.height / 2) != image.at(0, 0));
      const auto red = image.at(size.width / 2, size.height / 2) & 31, blue = image.at(size.width / 2, size.height / 2) >> 11;
      CHECK(red > blue);

      Image other(sdk::render_profiles3d[(i + 1) % sdk::render_profiles3d.size()]);
      CHECK(!scene->render(other.surface, render_error, nullptr));
      CHECK(render_error == sdk::Error3D::InvalidSurface);
      CHECK(std::string_view(session->error_text(render_error)).size() > 0);
    }
  }

  // Swapping sizes, as the editor does, ends one session before starting the next; views sharing a session keep
  // working, project assets loaded once serve every size, and returning to an earlier size works again.
  void sessions_swap_through_sizes_and_back() {
    Project project;
    std::vector<sdk::RenderProfile3D> order(sdk::render_profiles3d.begin(), sdk::render_profiles3d.end());
    order.push_back(sdk::render_profiles3d.front());
    order.push_back(sdk::render_profiles3d.back());
    for(const auto size : order) {
      const auto session = editor::create_preview_session3d(size);
      CHECK(session);
      const auto first = session->create_scene(), second = session->create_scene();
      for(auto *scene : {first.get(), second.get()}) {
        sdk::SceneError error;
        CHECK(scene->prepare(project.document, project.assets, error));
        scene->finish(true);
        sdk::Affine3D transform;
        CHECK(scene->world_transform(1, transform));
        CHECK(transform.m[11] == 5.0f);
        Image image(size);
        sdk::Error3D render_error;
        CHECK(scene->render(image.surface, render_error, nullptr));
        CHECK(image.at(size.width / 2, size.height / 2) != image.at(0, 0));
      }
    }
  }

  void unsupported_sizes_have_no_session() {
    CHECK(!editor::create_preview_session3d({320, 120}));
    CHECK(!editor::create_preview_session3d({}));
    bool listed = false;
    for(const auto size : sdk::render_profiles3d) listed |= same(size, editor::default_preview_size3d());
    CHECK(listed);
  }

  void viewport_option_accepts_auto_and_supported_sizes_only() {
    sdk::RenderProfile3D size{1, 1};
    CHECK(editor::parse_preview_size3d("auto", size) && !size.selected());
    CHECK(editor::parse_preview_size3d("480x272", size) && same(size, {480, 272}));
    CHECK(!editor::parse_preview_size3d("640X480", size) && same(size, {480, 272}));
    CHECK(!editor::parse_preview_size3d("320x200", size));
    CHECK(!editor::parse_preview_size3d("", size));
  }
}

int main() {
  every_supported_size_renders_at_its_compiled_size();
  sessions_swap_through_sizes_and_back();
  unsupported_sizes_have_no_session();
  viewport_option_accepts_auto_and_supported_sizes_only();
  std::puts("3D render size variant tests passed");
  return EXIT_SUCCESS;
}
