// The screen of a build with an output scale (-DBLIT3D_OUTPUT_SCALE=2), with or without a guard band:
// every way to show a 3D scene gives the 3D picture, graded once and enlarged once. At a scale of 1
// the same checks compare the paths with a picture graded independently.
#include "reprojection_3d.hpp"
#include "post_fx_3d.hpp"
#include "project_assets.hpp"
#include "physics_3d_components.hpp"
#include "three_d_components.hpp"
#include "graphics/font.hpp"
#include "graphics/surface.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
  using sdk::Renderer3D;
  using Mode = sdk::ReprojectionMode3D;
  const int scale = Renderer3D::output_scale();
  const int screen_width = Renderer3D::screen_width(), screen_height = Renderer3D::screen_height();
  const int view_width = screen_width / scale, view_height = screen_height / scale;
  const int render_width = Renderer3D::render_width(), render_height = Renderer3D::render_height();

  struct Image {
    int width, height;
    std::vector<uint16_t> pixels;
    blit::Surface surface;
    explicit Image(int w = screen_width, int h = screen_height)
      : width(w), height(h), pixels(size_t(w) * size_t(h), 0xBEEF),
        surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(w, h)) {}
    uint16_t &at(int x, int y) { return pixels[size_t(y) * size_t(width) + size_t(x)]; }
  };

  struct Project {
    std::filesystem::path root;
    Project() {
      const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
      root = std::filesystem::temp_directory_path() / ("blit-output-scale-" + std::to_string(stamp));
      std::filesystem::create_directories(root / "assets");
      std::ofstream(root / "assets/quad.mesh.json", std::ios::binary)
        << "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],"
           "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}";
      std::ofstream(root / "assets/red.material.json", std::ios::binary) << "{\"version\":1,\"color\":[255,0,0]}";
      std::ofstream(root / "assets/green.material.json", std::ios::binary) << "{\"version\":1,\"color\":[0,255,0]}";
    }
    ~Project() { std::error_code ignored; std::filesystem::remove_all(root, ignored); }
  };

  // A tilted red card before a green backdrop, graded by the camera's effects.
  const char *const effects = " PostFx3D exposure=.8 vignette=.7 tint_b=200 bloom_enabled=true bloom_threshold=.3\n";
  std::string scene_text(bool geometry, bool graded) {
    std::string text = "scene 1 Output\n";
    if(geometry)
      text += "entity backdrop\n Transform3D z=-1 scale_x=6 scale_y=5\n"
              " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json lighting=0\n"
              "entity card\n Transform3D x=.3 z=1 rotation_z=.25882 rotation_w=.96593\n"
              " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n";
    text += "entity camera\n Transform3D z=5\n Camera3D fov=60 near_plane=.1 far_plane=20\n";
    return graded ? text + effects : text;
  }
  sdk::PostFx3D scene_effects() {
    sdk::PostFx3D fx;
    fx.exposure = .8f;
    fx.vignette = .7f;
    fx.tint_b = 200;
    fx.bloom_enabled = true;
    fx.bloom_threshold = .3f;
    return fx;
  }

  struct View {
    std::shared_ptr<sdk::ProjectAssets> assets;
    sdk::Scene3D scene;
    explicit View(const Project &project, const std::string &text)
      : assets(std::make_shared<sdk::ProjectAssets>(project.root)), scene(config()) { load(text); }
    static sdk::Scene3DConfig config() {
      sdk::Scene3DConfig result;
      result.renderer = {8, 8, 8, 64 * 1024, {40, 90, 160}};
      result.max_objects = 16;
      result.max_draws = 8;
      return result;
    }
    static bool read(void *context, std::string_view, std::string_view &text) {
      text = *static_cast<const std::string *>(context);
      return true;
    }
    void load(std::string text) {
      sdk::SceneDocument document{{16, 64, 256, 4}};
      sdk::SceneError error;
      CHECK(sdk::read_scene_file(document, "test.scene", {&text, read}, error));
      if(!scene.prepare(document, assets, error)) test_support::fail(error.file, int(error.line), error.message);
      scene.finish(true);
    }
  };

  sdk::Camera3DValue camera_at(float x) {
    sdk::Camera3DValue camera;
    camera.position = {x, 0, 5};
    camera.target = {x, 0, 0};
    camera.near_plane = .1f;
    camera.far_plane = 20;
    return camera;
  }

  void enlarge(Image &view, Image &screen, sdk::UpscaleFilter3D filter) {
    if(scale == 1) screen.pixels = view.pixels;
    else sdk::upscale3d(view.pixels.data(), size_t(view.width), view.width, view.height, screen.pixels.data(), size_t(screen.width), filter);
  }

  // What the screen must show, made without the paths under test (call it while no other scene is alive,
  // since a process has one renderer): the whole render frame of an ungraded
  // scene, its centre cut out, graded once at the 3D size, then enlarged.
  Image expected(const Project &project, float x, bool graded = true, sdk::UpscaleFilter3D filter = sdk::UpscaleFilter3D::Nearest,
                 bool geometry = true) {
    View plain(project, scene_text(geometry, false));
    Image frame(render_width, render_height), view(view_width, view_height), screen;
    const auto camera = sdk::guard_band_camera3d(camera_at(x), view_width, view_height, render_width, render_height);
    sdk::Error3D error;
    CHECK(plain.scene.render(frame.surface, error, &camera));
    for(int row = 0; row < view_height; ++row)
      for(int column = 0; column < view_width; ++column)
        view.at(column, row) = frame.at(column + (render_width - view_width) / 2, row + (render_height - view_height) / 2);
    if(graded) {
      sdk::detail::PostFx3DPass pass;
      pass.prepare(view_width, view_height);
      CHECK(pass.apply(view.surface, scene_effects()));
    }
    enlarge(view, screen, filter);
    return screen;
  }

  sdk::ReprojectionSettings3D settings(Mode mode) {
    sdk::ReprojectionSettings3D result;
    result.mode = mode;
    result.log_switches = false;
    result.trace_frames = 16;
    return result;
  }

  void show(sdk::Reprojection3D &frames, Image &screen, float x) {
    sdk::Error3D error;
    if(!frames.render(screen.surface, camera_at(x), {}, error)) test_support::fail(__FILE__, __LINE__, sdk::error_text(error));
  }

  void every_render_shows_the_picture_graded_and_enlarged_once(const Project &project) {
    const Image first = expected(project, 0), second = expected(project, .4f);
    CHECK(first.pixels != second.pixels && first.pixels != expected(project, 0, false).pixels);
    View view(project, scene_text(true, true));
    sdk::Error3D error;
    Image screen;
    const auto camera = camera_at(0);
    CHECK(view.scene.render(screen.surface, error, &camera));
    CHECK(screen.pixels == first.pixels);
    {
      sdk::Reprojection3D off(view.scene, settings(Mode::Off));
      show(off, screen, .4f);
      CHECK(screen.pixels == second.pixels);
    }
    if(!sdk::Reprojection3D::available()) return;
    {
      // A fresh frame, then the still camera's crop of the same render: grading must not have touched it.
      sdk::Reprojection3D always(view.scene, settings(Mode::Always));
      for(int i = 0; i < 3; ++i) {
        show(always, screen, 0);
        CHECK(screen.pixels == first.pixels);
      }
    }
    {
      auto strict = settings(Mode::Always);
      strict.max_fill_span_px = 1;
      strict.max_missing_fraction = .0001f;
      sdk::Reprojection3D refreshed(view.scene, strict);
      show(refreshed, screen, -1);
      show(refreshed, screen, .4f);
      CHECK(refreshed.trace()[1].kind == sdk::ReprojectionFrameKind3D::QualityRefresh);
      CHECK(screen.pixels == second.pixels);
    }
    {
      auto warm = settings(Mode::Adaptive);
      warm.adaptive_on_ms = 0;
      warm.adaptive_off_ms = -1;
      warm.adaptive_dwell_ms = 0;
      sdk::Reprojection3D adaptive(view.scene, warm);
      for(int i = 0; i < 4; ++i) {
        show(adaptive, screen, 0);
        CHECK(!adaptive.warping() && screen.pixels == first.pixels);
      }
      // The kept native frame is the warp source, so it must have been kept ungraded.
      show(adaptive, screen, 0);
      CHECK(adaptive.warping() && screen.pixels == first.pixels);
    }
    {
      // The first image is shown twice, every later one a frame after it was asked for.
      sdk::Reprojection3D overlap(view.scene, settings(Mode::Overlap));
      const float places[] = {0, .4f, 0, 0};
      const Image *const shown[] = {&first, &first, &second, &first};
      for(int i = 0; i < 4; ++i) {
        show(overlap, screen, places[i]);
        CHECK(screen.pixels == shown[i]->pixels);
      }
      overlap.set_mode(Mode::Always);
      show(overlap, screen, .4f);
      CHECK(screen.pixels == second.pixels);
      overlap.set_mode(Mode::Overlap);
      show(overlap, screen, 0);
      CHECK(screen.pixels == first.pixels);
    }
  }

  void a_warped_picture_is_enlarged_whole(const Project &project) {
    if(!sdk::Reprojection3D::available()) return;
    const Image truth = expected(project, .1f);
    View view(project, scene_text(true, true));
    sdk::Reprojection3D always(view.scene, settings(Mode::Always));
    Image screen;
    show(always, screen, 0);
    show(always, screen, .1f);
    CHECK(always.trace()[1].kind == sdk::ReprojectionFrameKind3D::Warp);
    size_t wrong = 0;
    for(int y = 0; y < screen_height; ++y)
      for(int x = 0; x < screen_width; ++x) {
        CHECK(screen.at(x, y) == screen.at(x - x % scale, y - y % scale));
        const int got = screen.at(x, y), want = truth.pixels[size_t(y) * size_t(screen_width) + size_t(x)];
        wrong += std::abs((got & 31) - (want & 31)) > 3 || std::abs((got >> 5 & 63) - (want >> 5 & 63)) > 5;
      }
    CHECK(wrong < screen.pixels.size() / 20);
  }

  void an_empty_scene_is_cleared_graded_and_enlarged(const Project &project) {
    const Image cleared = expected(project, 0, true, sdk::UpscaleFilter3D::Nearest, false);
    Image screen;
    sdk::Error3D error;
    {
      // No renderer exists yet.
      View view(project, scene_text(false, true));
      CHECK(view.scene.render(screen.surface, error));
      CHECK(screen.pixels == cleared.pixels);
    }
    View view(project, scene_text(true, true));
    view.load(scene_text(false, true));
    CHECK(view.scene.render(screen.surface, error));
    CHECK(screen.pixels == cleared.pixels);
    for(const auto mode : {Mode::Off, Mode::Adaptive, Mode::Always, Mode::Overlap}) {
      sdk::Reprojection3D frames(view.scene, settings(mode));
      for(int i = 0; i < 2; ++i) {
        // Nothing of the last picture may stay on the screen.
        std::fill(screen.pixels.begin(), screen.pixels.end(), uint16_t(0xBEEF));
        show(frames, screen, .5f);
        CHECK(screen.pixels == cleared.pixels);
      }
    }
  }

  // A floor and a far wall under each part of the surroundings, on its own and all together.
  void the_surroundings_are_the_same_in_every_mode(const Project &project) {
    const std::string base = "scene 1 Around\nentity floor\n Transform3D y=-1 z=-6 rotation_x=-.70711 rotation_w=.70711 scale_x=9 scale_y=9\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n"
      "entity card\n Transform3D x=.3 z=1\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json cast_shadows=true\n"
      "entity sun\n Transform3D rotation_x=-.38268 rotation_w=.92388\n Light3D cast_shadows=true shadow_plane_y=-1\n"
      "entity camera\n Transform3D z=5\n Camera3D fov=60 near_plane=.1 far_plane=40\n";
    const std::string sky = "entity sky\n Sky3D time=17.2 clouds=.5\n", fog = "entity fog\n Fog3D start=4 end=14 use_sky_color=false r=200\n",
      rain = "entity rain\n Weather3D amount=1\n", snow = "entity snow\n Weather3D kind=1 amount=1\n",
      water = "entity water\n Transform3D y=-.9 z=1\n Water3D size_x=8 size_z=5\n",
      beam = "entity beam\n Transform3D x=-1 y=1.5 z=1.5\n LightBeam3D strength=1\n";
    const auto draw = [](View &view) {
      Image screen;
      sdk::Error3D error;
      const auto camera = camera_at(0);
      if(!view.scene.render(screen.surface, error, &camera)) test_support::fail(__FILE__, __LINE__, sdk::error_text(error));
      return screen.pixels;
    };
    View view(project, base);
    const auto bare = draw(view);
    for(const auto &part : {sky, fog, rain, snow, water, beam, sky + fog + rain + water + beam}) {
      view.load(base + part);
      const auto direct = draw(view);
      CHECK(direct != bare);
      for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Always}) {
        if(mode != Mode::Off && !sdk::Reprojection3D::available()) continue;
        sdk::Reprojection3D frames(view.scene, settings(mode));
        Image screen;
        for(int i = 0; i < 3; ++i) {
          show(frames, screen, 0);
          CHECK(screen.pixels == direct);
        }
      }
    }
    // The renderer outlives the scene, so its surroundings must not.
    view.load(base);
    CHECK(draw(view) == bare);
    // Surroundings alone are something to draw.
    const std::string alone = "scene 1 Alone\nentity camera\n Transform3D z=5\n Camera3D fov=60 near_plane=.1 far_plane=40\n Sky3D time=12\n";
    view.load(alone);
    CHECK(view.scene.has_geometry());
    const auto noon = draw(view);
    CHECK(std::adjacent_find(noon.begin(), noon.end(), std::not_equal_to<>()) != noon.end());
    if(!sdk::Reprojection3D::available()) return;
    sdk::Reprojection3D overlap(view.scene, settings(Mode::Overlap));
    Image screen;
    show(overlap, screen, 0);
    CHECK(screen.pixels == noon);
  }

  void the_filter_applies_to_every_path(const Project &project) {
    const Image smooth = expected(project, 0, true, sdk::UpscaleFilter3D::Edges);
    const Image plain = expected(project, 0);
    CHECK((smooth.pixels != plain.pixels) == (scale == 2));
    View view(project, scene_text(true, true));
    CHECK(view.scene.upscale_filter() == sdk::UpscaleFilter3D::Nearest);
    view.scene.set_upscale_filter(sdk::UpscaleFilter3D::Edges);
    Image screen;
    for(const auto mode : {Mode::Off, Mode::Adaptive, Mode::Always, Mode::Overlap}) {
      sdk::Reprojection3D frames(view.scene, settings(mode));
      show(frames, screen, 0);
      CHECK(screen.pixels == smooth.pixels);
    }
    view.scene.set_upscale_filter(sdk::UpscaleFilter3D::Nearest);
    sdk::Error3D error;
    const auto camera = camera_at(0);
    CHECK(view.scene.render(screen.surface, error, &camera));
    CHECK(screen.pixels == plain.pixels);
  }

  void text_over_the_scene_has_the_screens_resolution(const Project &project) {
    View view(project, scene_text(true, false));
    Image screen, blank;
    sdk::Error3D error;
    CHECK(view.scene.render(screen.surface, error));
    const auto world = screen.pixels;
    std::fill(blank.pixels.begin(), blank.pixels.end(), uint16_t(0));
    for(Image *image : {&screen, &blank}) {
      image->surface.pen = blit::Pen(255, 255, 255);
      image->surface.text("HUD 42", blit::minimal_font, blit::Point(screen_width - 41, screen_height - 11));
    }
    size_t lit = 0, split = 0;
    for(int y = 0; y < screen_height; ++y)
      for(int x = 0; x < screen_width; ++x) {
        const size_t i = size_t(y) * size_t(screen_width) + size_t(x);
        CHECK(screen.pixels[i] == (blank.pixels[i] ? blank.pixels[i] : world[i]));
        lit += blank.pixels[i] != 0;
        split += screen.at(x, y) != screen.at(x - x % scale, y - y % scale);
      }
    CHECK(lit > 20);
    CHECK((split > 0) == (scale == 2));
  }

  // A projected point, the drawn pixel, and a pick at that pixel agree in screen pixels.
  void screen_coordinates_round_trip(const Project &project) {
    View view(project, scene_text(true, false));
    Image screen;
    sdk::Error3D error;
    CHECK(view.scene.render(screen.surface, error));
    CHECK(blit::Size(screen_width, screen_height) == blit::Size(view_width * scale, view_height * scale));
    for(const sdk::Vec3D world : {sdk::Vec3D{.3f, 0, 1}, sdk::Vec3D{1, .2f, 1}, sdk::Vec3D{-.4f, .5f, 1}, sdk::Vec3D{.3f, -1, 1}}) {
      sdk::ProjectPoint3D point;
      CHECK(view.scene.world_to_screen(world, point));
      CHECK(point.in_frame < 1);
      // The card faces the camera at a distance of 4, 60 degrees high: independent pinhole arithmetic.
      const float half = float(screen_height) / 2, focal = half / std::tan(.5235988f);
      CHECK(std::fabs(point.x - (float(screen_width) / 2 + world.x * focal / 4)) < .01f);
      CHECK(std::fabs(point.y - (half - world.y * focal / 4)) < .01f);
      CHECK(screen.at(point.screen_x, point.screen_y) == 31);
      auto camera = camera_at(0);
      sdk::ScenePick3D hit;
      CHECK(view.scene.pick(camera, point.x, point.y, uint16_t(screen_width), uint16_t(screen_height), hit, error));
      CHECK(std::fabs(hit.point.x - world.x) < .01f && std::fabs(hit.point.y - world.y) < .01f);
      CHECK(std::fabs(hit.point.z - 1) < .01f);
    }
  }

  void only_screen_and_render_sizes_are_accepted(const Project &project) {
    View view(project, scene_text(true, true));
    sdk::Error3D error;
    Image wrong(screen_width - 2, screen_height), frame(render_width, render_height);
    CHECK(!view.scene.render(wrong.surface, error) && error == sdk::Error3D::InvalidSurface);
    CHECK(view.scene.render(frame.surface, error));
    if(!sdk::Reprojection3D::available()) return;
    sdk::Reprojection3D frames(view.scene, settings(Mode::Always));
    CHECK(!frames.render(wrong.surface, camera_at(0), {}, error) && error == sdk::Error3D::InvalidSurface);
  }

  void frames_do_not_allocate(const Project &project) {
    View view(project, scene_text(true, true) + "entity around\n Transform3D y=-1\n Sky3D time=17.5\n Fog3D\n Weather3D\n Water3D\n");
    Image screen;
    for(const auto filter : {sdk::UpscaleFilter3D::Nearest, sdk::UpscaleFilter3D::Edges}) {
      view.scene.set_upscale_filter(filter);
      sdk::Error3D error;
      const auto camera = camera_at(0);
      CHECK(view.scene.render(screen.surface, error, &camera));
      const size_t before = test_support::allocations;
      CHECK(view.scene.render(screen.surface, error, &camera));
      CHECK(test_support::allocations == before);
      for(const auto mode : {Mode::Off, Mode::Adaptive, Mode::Always, Mode::Overlap}) {
        sdk::Reprojection3D frames(view.scene, settings(mode));
        for(int i = 0; i < 3; ++i) show(frames, screen, .02f * float(i));
#if !defined(_ITERATOR_DEBUG_LEVEL) || _ITERATOR_DEBUG_LEVEL == 0
        // MSVC's debug library allocates for the Surface a render thread frame wraps.
        const size_t settled = test_support::allocations;
        for(int i = 3; i < 7; ++i) show(frames, screen, .02f * float(i));
        CHECK(test_support::allocations == settled);
#endif
      }
    }
  }
}

int main() {
  const Project project;
  every_render_shows_the_picture_graded_and_enlarged_once(project);
  a_warped_picture_is_enlarged_whole(project);
  an_empty_scene_is_cleared_graded_and_enlarged(project);
  the_surroundings_are_the_same_in_every_mode(project);
  the_filter_applies_to_every_path(project);
  text_over_the_scene_has_the_screens_resolution(project);
  screen_coordinates_round_trip(project);
  only_screen_and_render_sizes_are_accepted(project);
  frames_do_not_allocate(project);
  std::printf("output scale %d: %dx%d render, %dx%d screen passed\n", scale, render_width, render_height, screen_width, screen_height);
}
