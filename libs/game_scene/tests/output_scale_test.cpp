// The screen of a build with an output scale (-DBLIT3D_OUTPUT_SCALE=2), with or without a guard band:
// every way to show a 3D scene gives the 3D picture, graded once and enlarged once. At a scale of 1
// the same checks compare the paths with a picture graded independently.
#include "reprojection_3d.hpp"
#include "post_fx_3d.hpp"
#include "day_cycle_3d.hpp"
#include "../../three_d/detail/lens_flare.hpp"
#include "../../three_d/detail/sky.hpp"
#include "../../three_d/detail/weather.hpp"
#include "project_assets.hpp"
#include "physics_3d_components.hpp"
#include "three_d_components.hpp"
#include "graphics/font.hpp"
#include "graphics/surface.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "../../tests/support/png.hpp"

#include <algorithm>
#include <array>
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
      // Every texel has its own colour, so a place that is off by one shows.
      const auto texel = [](unsigned x, unsigned y) { return std::array<unsigned, 4>{x * 2, y * 8 & 255, (x * 8 ^ y * 16) & 255, 255}; };
      std::ofstream(root / "assets/sky.png", std::ios::binary) << test_support::rgba_png(128, 64, texel);
      std::ofstream(root / "assets/upper.png", std::ios::binary) << test_support::rgba_png(128, 32, texel);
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
    explicit View(const Project &project, const std::string &text, bool reuse_bands = false)
      : assets(std::make_shared<sdk::ProjectAssets>(project.root)), scene(config(reuse_bands)) { load(text); }
    static sdk::Scene3DConfig config(bool reuse_bands) {
      sdk::Scene3DConfig result;
      result.reuse_unchanged_bands = reuse_bands;
      result.renderer = {8, 8, 8, 256 * 1024, {40, 90, 160}};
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

  // Native for four frames, then always warping.
  sdk::ReprojectionSettings3D eager_adaptive() {
    auto result = settings(Mode::Adaptive);
    result.adaptive_on_ms = 0;
    result.adaptive_off_ms = -1;
    result.adaptive_dwell_ms = 0;
    return result;
  }

  void show(sdk::Reprojection3D &frames, Image &screen, const sdk::Camera3DValue &camera) {
    sdk::Error3D error;
    if(!frames.render(screen.surface, camera, {}, error)) test_support::fail(__FILE__, __LINE__, sdk::error_text(error));
  }
  void show(sdk::Reprojection3D &frames, Image &screen, float x) { show(frames, screen, camera_at(x)); }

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
      sdk::Reprojection3D adaptive(view.scene, eager_adaptive());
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
    const std::string sky = "entity sky\n Sky3D time=17.2 clouds=.5 lens_flare=.8\n", fog = "entity fog\n Fog3D start=4 end=14 use_sky_color=false r=200\n",
      rain = "entity rain\n Weather3D amount=1\n", snow = "entity snow\n Weather3D kind=1 amount=1\n",
      water = "entity water\n Transform3D y=-.9 z=1\n Water3D size_x=8 size_z=5\n",
      painted = "entity sky\n Sky3D time=17.2 lens_flare=.8 picture=assets/sky.png picture_yaw=100\n",
      soft = "entity sky\n Sky3D time=17.2 picture=assets/upper.png picture_smooth=true picture_yaw=-40 picture_clouds=true clouds=.6 cloud_softness=.2 cloud_picture=assets/upper.png\n",
      tinted = "entity sky\n Sky3D time=12 clouds=.5 sky_r=0 horizon_b=40 cloud_g=130 cloud_b=60 ground_g=90\n",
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
    for(const auto &part : {sky, fog, rain, snow, water, beam, painted, soft, tinted, sky + fog + rain + water + beam,
                            painted + "entity haze\n Fog3D start=4 end=14\n" + rain + water + beam}) {
      view.load(base + part);
      const auto direct = draw(view);
      CHECK(direct != bare);
      for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Always, Mode::Adaptive}) {
        if(mode != Mode::Off && !sdk::Reprojection3D::available()) continue;
        sdk::Reprojection3D frames(view.scene, mode == Mode::Adaptive ? eager_adaptive() : settings(mode));
        Image screen;
        for(int i = 0; i < 6; ++i) {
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

  // Shiny metal depends on the camera, so every mode must use the shown frame's own, still and after the
  // camera moved.
  void check_every_mode(View &view) {
    const auto direct = [&](float x) {
      Image screen;
      sdk::Error3D error;
      const auto camera = camera_at(x);
      if(!view.scene.render(screen.surface, error, &camera)) test_support::fail(__FILE__, __LINE__, sdk::error_text(error));
      return screen.pixels;
    };
    const auto first = direct(0), second = direct(.8f);
    CHECK(first != second);
    for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Always, Mode::Adaptive}) {
      if(mode != Mode::Off && !sdk::Reprojection3D::available()) continue;
      auto values = mode == Mode::Adaptive ? eager_adaptive() : settings(mode);
      // Any warp of the first picture to the second camera misses too much, so a fresh one is drawn.
      values.max_fill_span_px = 1;
      values.max_missing_fraction = .0001f;
      sdk::Reprojection3D frames(view.scene, values);
      Image screen;
      const size_t before = test_support::allocations;
      for(int i = 0; i < 6; ++i) {
        show(frames, screen, 0);
        CHECK(screen.pixels == first);
      }
      // Overlap shows a picture one frame after it was asked for.
      for(int i = 0; i < 3; ++i) show(frames, screen, .8f);
      CHECK(screen.pixels == second);
      if(mode == Mode::Off) CHECK(test_support::allocations == before);
    }
  }

  // A mirror and a large floor that reflect a built-in look and the sky.
  void reflections_are_the_same_in_every_mode(const Project &project) {
    const std::string text = "scene 1 Shiny\nentity floor\n Transform3D y=-1 rotation_x=-.70711 rotation_w=.70711 scale_x=9 scale_y=9\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json reflection=6 reflection_strength=.6\n"
      "entity card\n Transform3D x=.3 z=1 rotation_y=.25882 rotation_w=.96593\n MeshRenderer3D mesh=assets/quad.mesh.json reflection=3 reflection_g=200\n"
      "entity sun\n Transform3D rotation_x=-.38268 rotation_w=.92388\n Light3D\n"
      "entity camera\n Transform3D z=5\n Camera3D fov=60 near_plane=.1 far_plane=40\nentity sky\n Sky3D time=17.2";
    View view(project, text + "\n");
    check_every_mode(view);
    view.load(text + " picture=assets/sky.png\n");
    check_every_mode(view);
  }

  // Everything that is drawn over finished pixels treats metal like any other surface: a spot light makes what
  // it mirrors brighter, fog covers it, and its round shadow falls on the ground.
  void metal_shares_the_scene_with_light_fog_and_shadow(const Project &project) {
    enum Part { Gold = 1, Lamp = 2, Fog = 4, Shadow = 8, All = 15 };
    const auto text = [](int parts) {
      return std::string("scene 1 Gold\nentity floor\n Transform3D y=-1 rotation_x=-.70711 rotation_w=.70711 scale_x=9 scale_y=9\n"
        " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n"
        "entity ground\n Transform3D y=-1.1\n Collider3D size_x=18 size_y=.2 size_z=18\n"
        "entity card\n Transform3D x=.3 rotation_y=.25882 rotation_w=.96593\n MeshRenderer3D mesh=assets/quad.mesh.json") +
        (parts & Gold ? " reflection=3\n" : "\n") + (parts & Shadow ? " RoundShadow3D radius=1.5 opacity=.9 max_height=3 feet_y=-1\n" : "") +
        "entity sun\n Transform3D rotation_x=-.38268 rotation_w=.92388\n Light3D intensity=.4\n" +
        (parts & Lamp ? "entity lamp\n Transform3D x=.3 z=4\n Light3D kind=2 angle=60 range=12\n" : "") +
        (parts & Fog ? "entity fog\n Fog3D start=2 end=12 use_sky_color=false r=255 g=0 b=255\n" : "") +
        "entity camera\n Transform3D z=5\n Camera3D fov=60 near_plane=.1 far_plane=40\n";
    };
    View view(project, text(All));
    const auto draw = [&](int parts) {
      view.load(text(parts));
      Image screen;
      sdk::Error3D error;
      const auto camera = camera_at(0);
      if(!view.scene.render(screen.surface, error, &camera)) test_support::fail(__FILE__, __LINE__, sdk::error_text(error));
      return screen.pixels;
    };
    const auto all = draw(All), matt = draw(All - Gold), dark = draw(All - Lamp), clear = draw(All - Fog), bare = draw(All - Shadow);
    size_t metal = 0, brighter = 0, purple = 0, shaded = 0;
    for(size_t i = 0; i < all.size(); ++i) {
      shaded += all[i] != bare[i];
      if(all[i] == matt[i]) continue;
      ++metal;
      brighter += (all[i] >> 5 & 63) > (dark[i] >> 5 & 63);
      purple += (all[i] >> 5 & 63) < (clear[i] >> 5 & 63);
    }
    CHECK(metal > all.size() / 50);
    CHECK(brighter > metal * 9 / 10 && purple > metal * 9 / 10);
    CHECK(shaded > all.size() / 400);
    view.load(text(All));
    check_every_mode(view);
  }

  // A red card a quarter of a metre from the eye, nearer than any drop, in front of a sky at sunset.
  std::string card_text(float x, bool rain, bool flare) {
    return "scene 1 Card\nentity card\n Transform3D x=" + std::to_string(x) + " y=.046 z=4.75 scale_x=.05 scale_y=.05\n"
           " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n"
           "entity camera\n Transform3D z=5\n Camera3D fov=60 near_plane=.1 far_plane=40\n"
           "entity around\n Sky3D time=17.2 clouds=0 lens_flare=" + (flare ? "1" : "0") + "\n Weather3D amount=1 wind_x=2 enabled=" + (rain ? "true" : "false") + "\n";
  }

  // `bare` with the drops and the glare that belong to `camera`, made from the kernels alone: only the
  // card is nearer than the drops and hides the sun. Counts the sun's free points.
  Image layered(Image &bare, const sdk::Camera3DValue &camera, const sdk::Weather3DValue &weather, bool flare, int &points) {
    namespace fx = sdk::effects;
    Image view(view_width, view_height), keys(view_width, view_height), screen;
    for(int y = 0; y < view_height; ++y)
      for(int x = 0; x < view_width; ++x) {
        view.at(x, y) = bare.at(x * scale, y * scale);
        keys.at(x, y) = view.at(x, y) == 31 ? 32767 : 1;
      }
    const fx::Band band{view.pixels.data(), size_t(view_width), keys.pixels.data(), size_t(view_width), view_width, 0, view_height};
    fx::View eye;
    CHECK(eye.set(camera, view_width, view_height));
    if(weather.enabled) {
      static fx::PreparedWeather drops;
      fx::prepare_weather(weather, eye, fx::RedBits::Low, drops);
      fx::draw_weather(band, drops, 1);
    }
    const auto sky = sdk::day_state3d(17.2f, 0).sky;
    const auto sun = fx::flare_sun(eye, sky.sun, fx::sun_radius(eye));
    const float visible = fx::flare_visibility(fx::flare_visible(keys.pixels.data(), size_t(view_width), view_width, 0, view_height, sun, 1));
    points = int(std::lround(visible * float(fx::flare_points)));
    if(flare) fx::draw_flare(band, fx::prepare_flare(sun, view_width, view_height, sky.sun_color, sky.sun_strength * visible, fx::RedBits::Low));
    enlarge(view, screen, sdk::UpscaleFilter3D::Nearest);
    return screen;
  }

  // In every mode, whatever the camera does: what is drawn after the picture follows the shown frame's own
  // camera and depth. A warp of a picture with drops or glare in it could not give these pixels.
  void weather_and_flare_belong_to_the_shown_picture(const Project &project) {
    // The card beside the sun, over half of it, and over all of it.
    constexpr float beside = .05f, half = -.0765f, over = -.0265f;
    const auto start = camera_at(0);
    auto moved = camera_at(.006f), turned = start;
    turned.target.x = .15f;
    bool seen[3] = {};
    View view(project, card_text(beside, false, false));
    for(const float card : {beside, half, over})
      for(const auto &next : {moved, turned})
        for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Always, Mode::Adaptive}) {
          if(mode != Mode::Off && !sdk::Reprojection3D::available()) continue;
          // No frame after the first warp: which render it would start from depends on the threads.
          std::vector<sdk::Camera3DValue> cameras{start, next};
          if(mode == Mode::Overlap) cameras = {start, next, start, start};
          if(mode == Mode::Adaptive) cameras = {start, next, start, start, next};
          const auto play = [&](bool rain, bool flare, sdk::Weather3DValue &weather) {
            view.load(card_text(card, rain, flare));
            sdk::ScenePacket3D packet;
            sdk::Error3D error;
            CHECK(view.scene.record(packet, error, &start));
            weather = packet.environment.weather;
            std::vector<Image> shown;
            shown.reserve(cameras.size());
            sdk::Reprojection3D frames(view.scene, mode == Mode::Adaptive ? eager_adaptive() : settings(mode));
            for(const auto &camera : cameras) {
              shown.emplace_back();
              show(frames, shown.back(), camera);
            }
            const auto kind = frames.trace()[cameras.size() - 1].kind;
            CHECK((kind == sdk::ReprojectionFrameKind3D::Warp) == (mode == Mode::Always || mode == Mode::Adaptive));
            return shown;
          };
          sdk::Weather3DValue weather;
          auto bare = play(false, false, weather);
          CHECK(!weather.enabled);
          for(const auto &[rain, flare] : {std::pair{true, false}, {false, true}, {true, true}}) {
            auto shown = play(rain, flare, weather);
            for(size_t i = 0; i < cameras.size(); ++i) {
              int points = 0;
              const auto &camera = cameras[mode == Mode::Overlap && i ? i - 1 : i];
              const Image expected = layered(bare[i], camera, weather, flare, points);
              CHECK(shown[i].pixels == expected.pixels);
              CHECK((expected.pixels != bare[i].pixels) == (rain || points > 0));
              seen[points == 0 ? 0 : points == sdk::effects::flare_points ? 2 : 1] = true;
            }
          }
        }
    CHECK(seen[0] && seen[1] && seen[2]);
  }

  // Bands copied from the last frame keep what they know about the sun.
  void reused_bands_keep_the_flare(const Project &project) {
    View view(project, card_text(-.0765f, false, true), true);
    const auto camera = camera_at(0);
    Image first, again;
    sdk::Error3D error;
    CHECK(view.scene.render(first.surface, error, &camera));
    for(int i = 0; i < 3; ++i) {
      CHECK(view.scene.render(again.surface, error, &camera));
      CHECK(again.pixels == first.pixels);
    }
    view.load(card_text(-.0765f, false, false));
    CHECK(view.scene.render(again.surface, error, &camera));
    CHECK(again.pixels != first.pixels);
  }

  // Once render() returns, the screen is the game's: nothing reaches what it draws on top.
  void a_hud_stays_untouched(const Project &project) {
    View view(project, card_text(.05f, true, true));
    for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Always, Mode::Adaptive}) {
      sdk::Reprojection3D frames(view.scene, mode == Mode::Adaptive ? eager_adaptive() : settings(mode));
      Image screen;
      for(int i = 0; i < 6; ++i) show(frames, screen, .001f * float(i));
      std::fill(screen.pixels.begin(), screen.pixels.end(), uint16_t(0xBEEF));
      frames.stop();
      CHECK(std::count(screen.pixels.begin(), screen.pixels.end(), uint16_t(0xBEEF)) == ptrdiff_t(screen.pixels.size()));
    }
  }

  // The renderer outlives a scene, but its sun does not.
  void an_empty_scene_has_no_flare(const Project &project) {
    const std::string empty = "scene 1 Empty\nentity camera\n Transform3D z=5\n Camera3D fov=60 near_plane=.1 far_plane=40\n";
    View view(project, empty);
    Image cleared, screen;
    sdk::Error3D error;
    CHECK(view.scene.render(cleared.surface, error));
    for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Always}) {
      view.load(card_text(.05f, true, true));
      sdk::Reprojection3D frames(view.scene, settings(mode));
      for(int i = 0; i < 2; ++i) show(frames, screen, 0);
      view.load(empty);
      for(int i = 0; i < 2; ++i) {
        show(frames, screen, 0);
        CHECK(screen.pixels == cleared.pixels);
      }
    }
  }

  // A lamp over a dim scene, and a flashlight the camera carries.
  const char *const lamp = "entity lamp\n Transform3D x=-1 y=1 z=3\n Light3D kind=2 angle=50 range=9 intensity=.8 r=200\n";
  const char *const torch = "entity torch\n Transform3D x=.2\n Parent3D parent=@camera\n Light3D kind=2 softness=1 intensity=.5\n";
  void spot_lights_are_the_same_in_every_mode(const Project &project) {
    const auto draw = [](View &view) {
      Image screen;
      sdk::Error3D error;
      const auto camera = camera_at(0);
      if(!view.scene.render(screen.surface, error, &camera)) test_support::fail(__FILE__, __LINE__, sdk::error_text(error));
      return screen.pixels;
    };
    View view(project, scene_text(true, false));
    const auto bare = draw(view);
    std::vector<uint16_t> previous = bare;
    for(const auto &lights : {std::string(lamp), std::string(lamp) + torch}) {
      view.load(scene_text(true, false) + lights);
      const auto direct = draw(view);
      CHECK(direct != previous);
      previous = direct;
      if(!sdk::Reprojection3D::available()) continue;
      for(const auto mode : {Mode::Off, Mode::Overlap, Mode::Adaptive, Mode::Always}) {
        sdk::Reprojection3D frames(view.scene, settings(mode));
        Image screen;
        for(int i = 0; i < 3; ++i) {
          show(frames, screen, 0);
          CHECK(screen.pixels == direct);
        }
      }
    }
    // Nor in the picture of a scene with nothing to draw.
    view.load(scene_text(false, false));
    const auto cleared = draw(view);
    CHECK(std::all_of(cleared.begin(), cleared.end(), [&](uint16_t pixel) { return pixel == cleared.front(); }));
    // The renderer outlives the scene, and its lights must not.
    view.load(scene_text(true, false));
    CHECK(draw(view) == bare);
  }

  // Night dims the sun and the ambient light, never a lamp. The lamp shines on what lies under clear water,
  // but not on the water's own colour.
  void a_lamp_stays_on_at_night_and_leaves_the_water_alone(const Project &project) {
    const std::string floor = "scene 1 Night\nentity floor\n Transform3D y=-1 rotation_x=-.70711 rotation_w=.70711 scale_x=9 scale_y=9\n"
      " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/green.material.json\n"
      "entity sun\n Transform3D rotation_x=-.38268 rotation_w=.92388\n Light3D\n"
      "entity camera\n Transform3D y=1 z=5\n Camera3D fov=60 near_plane=.1 far_plane=40\n";
    const std::string down = "entity lamp\n Transform3D y=2 rotation_x=-.70711 rotation_w=.70711\n Light3D kind=2 angle=50 range=9\n";
    const auto camera = camera_at(0);
    sdk::Error3D error;
    {
      View view(project, floor + down + "entity sky\n Sky3D time=12\n");
      sdk::ScenePacket3D day, night;
      CHECK(view.scene.record(day, error, &camera));
      view.load(floor + down + "entity sky\n Sky3D time=0\n");
      CHECK(view.scene.record(night, error, &camera));
      CHECK(night.light_intensity < day.light_intensity && night.ambient < day.ambient);
      CHECK(night.spots[0].intensity == 1 && night.spots[0].intensity == day.spots[0].intensity && night.spots[1].intensity == 0);
    }
    const auto changed = [&](const std::string &more) {
      std::vector<uint16_t> pictures[2];
      for(const bool lit : {false, true}) {
        View view(project, floor + (lit ? down : "") + more);
        Image screen;
        CHECK(view.scene.render(screen.surface, error, &camera));
        pictures[lit] = screen.pixels;
      }
      size_t count = 0;
      for(size_t i = 0; i < pictures[0].size(); ++i) count += pictures[0][i] != pictures[1][i];
      return count;
    };
    const std::string water = "entity water\n Transform3D y=-.95\n Water3D size_x=18 size_z=18 reflection=.5 clarity=";
    const size_t dry = changed("");
    CHECK(dry > size_t(screen_width) * size_t(screen_height) / 50);
    CHECK(changed(water + "1\n") > dry / 2);
    CHECK(changed(water + "0\n") == 0);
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
    View view(project, scene_text(true, true) + "entity around\n Transform3D y=-1\n Sky3D time=17.5 lens_flare=.6\n Fog3D\n Weather3D\n Water3D\n" + lamp + torch);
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
  reflections_are_the_same_in_every_mode(project);
  metal_shares_the_scene_with_light_fog_and_shadow(project);
  weather_and_flare_belong_to_the_shown_picture(project);
  reused_bands_keep_the_flare(project);
  a_hud_stays_untouched(project);
  an_empty_scene_has_no_flare(project);
  spot_lights_are_the_same_in_every_mode(project);
  a_lamp_stays_on_at_night_and_leaves_the_water_alone(project);
  the_filter_applies_to_every_path(project);
  text_over_the_scene_has_the_screens_resolution(project);
  screen_coordinates_round_trip(project);
  only_screen_and_render_sizes_are_accepted(project);
  frames_do_not_allocate(project);
  std::printf("output scale %d: %dx%d render, %dx%d screen passed\n", scale, render_width, render_height, screen_width, screen_height);
}
