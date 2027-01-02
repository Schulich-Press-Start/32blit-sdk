#include "game_scene.hpp"
#include "../../tests/support/allocation_guard.hpp"
#include "../../tests/support/check.hpp"
#include "../../tests/support/api_stub.hpp"
#include "scene_3d_game.hpp"
#include "project_assets.hpp"
#include "engine/api_private.hpp"
#include "engine/update_hooks.hpp"
#include "engine/render_timing.hpp"
#include "audio/audio.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <vector>

namespace {
  uint32_t clock_time = 1000;
  using test_support::allocations;
  bool near(float a, float b) { return std::fabs(a - b) < .00001f; }
  uint32_t milliseconds() { return clock_time; }
  uint32_t microseconds() {
    static const auto epoch = std::chrono::steady_clock::now();
    return uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - epoch).count());
  }
  uint32_t maximum_timer() { return std::numeric_limits<uint32_t>::max(); }
  uint32_t random_value() {
    static uint32_t state = 0x32b117u;
    state = state * 1664525u + 1013904223u;
    return state;
  }
  void debug_line(const char *text) { std::fprintf(stderr, "%s\n", text); }
  blit::AudioChannel audio_channels[CHANNEL_COUNT];
  const blit::APIConst graphics_api = [] {
    blit::APIConst result{};
    result.version_major = blit::api_version_major;
    result.version_minor = blit::api_version_minor;
    result.channels = audio_channels;
    result.now = milliseconds; result.random = random_value; result.debug = debug_line;
    result.get_us_timer = microseconds; result.get_max_us_timer = maximum_timer;
    return result;
  }();
}
BLIT_TEST_API(graphics_api)


namespace {
  constexpr unsigned char sprite_png[] = {137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,4,0,0,0,2,8,6,0,0,0,127,168,125,99,0,0,0,26,73,68,65,84,120,156,99,248,207,192,240,159,1,4,254,67,104,70,16,19,196,2,49,64,66,0,136,178,6,252,71,66,67,59,0,0,0,0,73,69,78,68,174,66,96,130};
  constexpr const char *quad_json =
    "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],"
    "[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}";
  struct Project {
    std::filesystem::path previous = std::filesystem::current_path(), root;
    Project() {
      const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
      root = std::filesystem::temp_directory_path() / ("blit-game-motion-" + std::to_string(stamp));
      CHECK(std::filesystem::create_directory(root));
      CHECK(std::filesystem::create_directory(root / "assets"));
      put("assets/actor.png", std::string(reinterpret_cast<const char *>(sprite_png), sizeof(sprite_png)));
      put("assets/actor.sprite.json", "{\"image\":\"assets/actor.png\",\"frame_width\":2,\"frame_height\":2,\"clips\":{"
        "\"still\":{\"loop\":false,\"frames\":[{\"cell\":1,\"duration_ms\":100}]}}}");
      put("assets/quad.mesh.json", quad_json);
      put("assets/red.material.json", "{\"version\":1,\"color\":[255,0,0]}");
      put("assets/panel.ui.json", "{\"width\":16,\"height\":16,\"widgets\":[{\"id\":\"go\",\"kind\":\"button\",\"x\":0,\"y\":0,\"w\":16,\"h\":16,\"text\":\"\"}]}");
      put("blit-project.json", "{\"scene\":\"motion.scene\"}");
      std::filesystem::current_path(root);
      clock_time = 1000;
      blit::detail::reset_fixed_update_clock();
    }
    ~Project() {
      std::filesystem::current_path(previous);
      std::error_code error;
      std::filesystem::remove_all(root, error);
    }
    void put(const char *path, const std::string &text) {
      std::ofstream output(root / path, std::ios::binary);
      output.write(text.data(), std::streamsize(text.size()));
      output.close();
      CHECK(bool(output));
    }
  };
  struct Frame {
    std::vector<uint16_t> pixels;
    blit::Surface surface;
    explicit Frame(blit::Size size)
      : pixels(size_t(size.w) * size.h), surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, size) {}
    void clear() { std::fill(pixels.begin(), pixels.end(), 0); }
    bool nonzero(int x, int y, int w = 2, int h = 2) const {
      for(int row = y; row < y + h; ++row) for(int column = x; column < x + w; ++column)
        if(pixels[size_t(row) * surface.bounds.w + column]) return true;
      return false;
    }
  };
  template<class F> void committed_update(uint32_t interval_start, F &&update) {
    blit::detail::begin_fixed_update(interval_start, 10);
    clock_time = interval_start + 10;
    update();
    blit::detail::end_fixed_update(interval_start, 10);
    clock_time = interval_start + 15;
  }
  uint32_t document_index(const sdk::SceneRuntime &runtime, sdk::Entity entity) {
    for(uint32_t index = 0; index < runtime.object_binding_count(); ++index) {
      const auto bound = runtime.object_binding(index);
      if(bound.index() == entity.index() && bound.generation() == entity.generation()) return index;
    }
    CHECK(false);
    return sdk::scene_end;
  }

  // The motion project opened, with the hero and its live Transform2D.
  struct MotionGame {
    Project project;
    sdk::GameScene game{16};
    sdk::Entity hero;
    sdk::Transform2D *position = nullptr;
    MotionGame() {
      project.put("motion.scene", "scene 1 Motion\nentity hero\n Transform2D x=10 y=4\n Sprite asset=assets/actor clip=still\n"
        " BoxCollider2D\nentity camera\n Transform2D\n Camera2D follow=@hero clamp_to_map=false\n");
      project.put("destination.scene", "scene 1 Destination\nentity hero\n Transform2D x=60 y=4\n Sprite asset=assets/actor clip=still\n"
        "entity arrival\n Transform2D x=300 y=8\nentity camera\n Transform2D\n Camera2D follow=@hero clamp_to_map=false\n");
      project.put("bad.scene", "scene 1 Bad\nentity hero\n Transform2D\n Sprite asset=assets/missing\n");
      CHECK(game.open());
      hero = game.world.find("hero");
      position = game.world.get<sdk::Transform2D>(hero);
      CHECK(position);
    }
  };

  // Drawing samples between the last two committed updates and leaves the simulation pose alone.
  void rendering_samples_committed_updates_without_touching_simulation() {
    MotionGame motion;
    auto &game = motion.game;
    auto hero = motion.hero;
    auto *position = motion.position;
    sdk::Transform2D sampled;
    CHECK(!game.motion_interpolation());
    position->x = 12;
    CHECK(game.sample_render_transform(hero, 1005, sampled) && sampled.x == 12);
    position->x = 10;
    CHECK(game.set_motion_interpolation(true));
    // This represents a timer edit before the fixed Update observer pair.
    position->x = 20;
    committed_update(1000, [&] { position->x = 30; });
    CHECK(game.sample_render_transform(hero, 1015, sampled) && sampled.x == 20);
    blit::Point origin;
    CHECK(game.camera_origin("camera", {8,8}, origin) && origin.x == 16 && origin.y == 0);
    Frame frame({64,16});
    char before[4096], after[4096];
    const auto saved = game.scene_runtime()->save(before, sizeof(before));
    CHECK(saved > 0);
    CHECK(game.draw_to(frame.surface, 1015));
    CHECK(frame.nonzero(20,4) && !frame.nonzero(30,4));
    CHECK(position->x == 30);
    CHECK(game.scene_runtime()->save(after, sizeof(after)) == saved && std::memcmp(before, after, size_t(saved)) == 0);
    // Explicit draw timestamps must also drive the followed view, not a later API clock.
    Frame camera_frame({8,8});
    blit::screen = camera_frame.surface;
    clock_time = 1019;
    CHECK(game.draw_from_camera(1015, "camera"));
    CHECK(camera_frame.nonzero(4,4));
    blit::screen = blit::Surface(nullptr, blit::PixelFormat::M, {0,0});
    clock_time = 1015;
    frame.clear();
    const auto allocated = allocations;
    for(unsigned render = 0; render < 8; ++render) {
      CHECK(game.draw_to(frame.surface, 1015));
      CHECK(game.camera_origin("camera", {8,8}, origin) && origin.x == 16);
      CHECK(game.sample_render_transform(hero, 1015, sampled) && sampled.x == 20);
    }
    CHECK(allocations == allocated);
  }

  void reset_render_interpolation_snaps_to_the_current_pose() {
    MotionGame motion;
    auto &game = motion.game;
    auto hero = motion.hero;
    auto *position = motion.position;
    sdk::Transform2D sampled;
    CHECK(game.set_motion_interpolation(true));
    position->x = 200;
    game.reset_render_interpolation();
    CHECK(game.sample_render_transform(hero, 1010, sampled) && sampled.x == 200);
    CHECK(game.sample_render_transform(hero, 1015, sampled) && sampled.x == 200);
    committed_update(1010, [&] { position->x = 210; });
    CHECK(game.sample_render_transform(hero, 1025, sampled) && sampled.x == 205);
    committed_update(1020, [] {});
    CHECK(game.sample_render_transform(hero, 1035, sampled) && sampled.x == 210);
  }

  // A reload or travel starts a fresh history; a failed load keeps the previous one.
  void reload_and_travel_restart_history_and_failed_loads_keep_it() {
    MotionGame motion;
    auto &game = motion.game;
    auto hero = motion.hero;
    auto *position = motion.position;
    sdk::Transform2D sampled;
    CHECK(game.set_motion_interpolation(true));
    sdk::SceneError error;
    CHECK(game.scene_runtime()->load("motion.scene", error));
    CHECK(!game.world.alive(hero));
    hero = game.world.find("hero");
    position = game.world.get<sdk::Transform2D>(hero);
    CHECK(game.sample_render_transform(hero, 1035, sampled) && sampled.x == 10);
    committed_update(1030, [&] { position->x = 30; });
    CHECK(game.sample_render_transform(hero, 1045, sampled) && sampled.x == 20);
    CHECK(!game.scene_runtime()->load("bad.scene", error));
    CHECK(game.world.alive(hero) && position->x == 30);
    CHECK(game.sample_render_transform(hero, 1045, sampled) && sampled.x == 20);
    CHECK(game.travel("destination.scene", "hero", "arrival"));
    CHECK(!game.world.alive(hero));
    hero = game.world.find("hero");
    CHECK(game.sample_render_transform(hero, 1045, sampled) && sampled.x == 300 && sampled.y == 8);
    CHECK(game.set_motion_interpolation(false));
    game.world.get<sdk::Transform2D>(hero)->x = 400;
  }


  std::string scene_3d(float parent_x, float hero_x, float camera_z, float sprite_x, float ui_x) {
    return "scene 1 Motion3D\nentity parent\n Transform3D x=" + std::to_string(parent_x) +
      "\nentity hero\n Transform3D x=" + std::to_string(hero_x) +
      "\n Parent3D parent=@parent\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n"
      "entity camera\n Transform3D z=" + std::to_string(camera_z) + "\n Parent3D parent=@parent\n Camera3D far_plane=40\n"
      "entity sprite\n Transform3D x=" + std::to_string(sprite_x) +
      "\n Parent3D parent=@parent\n Sprite3D asset=assets/actor clip=still width=1 height=1 pivot_y=0.5 billboard=0\n"
      "entity panel\n Transform3D y=2 x=" + std::to_string(ui_x) +
      "\n Parent3D parent=@parent\n Ui3D asset=assets/panel.ui.json width=1 height=1 billboard=0\n";
  }

  void shared_3d_history_drives_render_hierarchy_camera_billboards_and_picking() {
    Project project;
    project.put("motion.scene", scene_3d(0,2,5,-2,0));
    sdk::GameScene game(16);
    sdk::GameScene3D view(game);
    CHECK(game.open());
    const auto parent = game.world.find("parent"), hero = game.world.find("hero"), camera_entity = game.world.find("camera");
    const auto sprite = game.world.find("sprite"), panel = game.world.find("panel");
    CHECK(game.set_motion_interpolation(true));
    committed_update(1000, [&] {
      game.world.get<sdk::Transform3D>(parent)->x = 2;
      game.world.get<sdk::Transform3D>(hero)->x = 4;
      game.world.get<sdk::Transform3D>(camera_entity)->z = 7;
      game.world.get<sdk::Transform3D>(sprite)->x = 0;
      game.world.get<sdk::Transform3D>(panel)->x = 2;
      view.update(1000);
    });
    const auto hero_document = document_index(*game.scene_runtime(), hero);
    sdk::Affine3D world, parent_world;
    CHECK(view.scene().world_transform(hero_document, world) && near(world.m[3], 4));
    CHECK(view.scene().parent_transform(hero_document, parent_world) && near(parent_world.m[3], 1));
    sdk::Transform3D sampled;
    CHECK(game.sample_render_transform(hero, 1015, sampled) && sampled.x == 3);
    CHECK(game.world.get<sdk::Transform3D>(hero)->x == 4);
    const blit::Size size(sdk::Renderer3D::render_width(), sdk::Renderer3D::render_height());
    Frame actual(size), expected(size);
    sdk::SceneDocument reference_document({16,160,768,4});
    sdk::SceneError scene_error;
    CHECK(sdk::read_scene(reference_document, scene_3d(1,3,6,-1,1), "reference.scene", {}, scene_error));
    sdk::Scene3D reference(view.scene().session());
    CHECK(reference.prepare(reference_document, game.project_assets(), scene_error));
    reference.finish(true);
    // An authoring view is never sampled, even when a caller supplies a sampler.
    reference.set_render_transform_sampler({nullptr,nullptr,[](const void *,sdk::Entity,uint32_t,sdk::Transform3D &) noexcept { return false; }});
    sdk::Error3D error;
    CHECK(reference.render(expected.surface, error));
    char before[16384], after[16384];
    const auto saved = game.scene_runtime()->save(before, sizeof(before));
    CHECK(saved > 0);
    CHECK(view.render(actual.surface, error));
    CHECK(actual.pixels == expected.pixels);
    CHECK(game.scene_runtime()->save(after, sizeof(after)) == saved && std::memcmp(before, after, size_t(saved)) == 0);
    sdk::Camera3DValue camera;
    camera.position = {1,0,6}; camera.target = {1,0,5}; camera.far_plane = 40;
    sdk::Vec3D sprite_corners[4], ui_corners[4];
    CHECK(view.scene().billboard_corners(document_index(*game.scene_runtime(), sprite), sdk::SceneBillboardKind3D::Sprite, camera, sprite_corners));
    CHECK(near((sprite_corners[0].x + sprite_corners[1].x) * .5f, 0));
    CHECK(view.scene().billboard_corners(document_index(*game.scene_runtime(), panel), sdk::SceneBillboardKind3D::Ui, camera, ui_corners));
    CHECK(near((ui_corners[0].x + ui_corners[1].x) * .5f, 2));
    const float focal = size.h / (2 * std::tan(3.14159265358979323846f / 6));
    sdk::ScenePick3D hit;
    CHECK(view.scene().pick(camera, size.w * .5f + 3 * focal / 6, size.h * .5f, size.w, size.h, hit, error));
    CHECK(hit.entity.index() == hero.index() && near(hit.point.x, 4));
    CHECK(view.scene().pick(camera, size.w * .5f + focal / 6, size.h * .5f - 2 * focal / 6, size.w, size.h, hit, error));
    CHECK(hit.ui && hit.entity.index() == panel.index());
    const auto allocated = allocations;
    for(unsigned render = 0; render < 8; ++render) {
      CHECK(view.render(actual.surface, error));
      CHECK(actual.pixels == expected.pixels);
      CHECK(view.scene().world_transform(hero_document, world) && near(world.m[3], 4));
    }
    CHECK(allocations == allocated);
    game.world.get<sdk::Transform3D>(hero)->x = 40;
    view.reset_clock(1015);
    CHECK(game.sample_render_transform(hero, 1015, sampled) && sampled.x == 40);
    CHECK(view.scene().world_transform(hero_document, world) && near(world.m[3], 42));
    CHECK(game.world.get<sdk::Transform3D>(parent)->x == 2 && game.world.get<sdk::Transform3D>(hero)->x == 40);
    CHECK(game.set_motion_interpolation(false));
    game.world.get<sdk::Transform3D>(hero)->x = 4;
    CHECK(view.scene().world_transform(hero_document, world) && near(world.m[3], 6));
  }

  void unchanged_local_poses_follow_sampled_parents_and_live_reparenting() {
    Project project;
    project.put("motion.scene", scene_3d(0,2,5,-2,0));
    sdk::GameScene game(16);
    sdk::GameScene3D view(game);
    CHECK(game.open());
    const auto parent=game.world.find("parent"), hero=game.world.find("hero");
    const auto index=document_index(*game.scene_runtime(),hero);
    CHECK(game.set_motion_interpolation(true));
    committed_update(1000,[&] {
      game.world.get<sdk::Transform3D>(parent)->x=2;
      view.update(1000);
    });
    sdk::Affine3D world;
    // The child's local pose never changed; its sampled ancestor still must move it.
    CHECK(view.scene().world_transform(index,world) && near(world.m[3],3));
    committed_update(1010,[&] {
      game.world.get<sdk::Transform3D>(parent)->x=4;
      view.update(1010);
    });
    CHECK(view.scene().world_transform(index,world) && near(world.m[3],5));
    CHECK(game.set_motion_interpolation(false));
    CHECK(view.scene().world_transform(index,world) && near(world.m[3],6));
    CHECK(game.set_motion_interpolation(true));
    CHECK(view.scene().world_transform(index,world) && near(world.m[3],6));
    game.world.get<sdk::Parent3D>(hero)->parent={};
    CHECK(view.scene().world_transform(index,world) && near(world.m[3],2));
    game.world.get<sdk::Parent3D>(hero)->parent=parent;
    CHECK(view.scene().world_transform(index,world) && near(world.m[3],6));
    const blit::Size size(sdk::Renderer3D::render_width(),sdk::Renderer3D::render_height());
    Frame frame(size);
    sdk::Error3D error;
    CHECK(view.render(frame.surface,error));
    const auto allocated=allocations;
    for(unsigned repeat=0;repeat<8;++repeat) {
      CHECK(view.render(frame.surface,error));
      CHECK(view.scene().world_transform(index,world) && near(world.m[3],6));
    }
    CHECK(allocations==allocated);
    // Reusing a validated pose must not hide a later invalid component edit.
    game.world.get<sdk::Transform3D>(hero)->scale_x=0;
    CHECK(!view.render(frame.surface,error) && error==sdk::Error3D::InvalidTransform);
    game.world.get<sdk::Transform3D>(hero)->scale_x=1;
    CHECK(view.render(frame.surface,error));
  }

  void observer_budget_is_released_on_scene_destruction() {
    std::array<std::unique_ptr<sdk::GameScene>,16> owners;
    for(auto &owner : owners) {
      owner = std::make_unique<sdk::GameScene>(1);
      CHECK(owner->set_motion_interpolation(true));
    }
    sdk::GameScene extra(1);
    sdk::ComponentPool<sdk::Transform2D> transforms(extra.world, 1);
    const auto actor = extra.world.create();
    CHECK(extra.world.add<sdk::Transform2D>(actor));
    CHECK(!extra.set_motion_interpolation(true) && !extra.motion_interpolation());
    owners[0].reset();
    CHECK(extra.set_motion_interpolation(true));
    committed_update(3000, [&] { extra.world.get<sdk::Transform2D>(actor)->x = 20; });
    sdk::Transform2D sampled;
    CHECK(extra.sample_render_transform(actor, 3015, sampled) && sampled.x == 10);
    CHECK(extra.set_motion_interpolation(false));
    CHECK(extra.sample_render_transform(actor, 3015, sampled) && sampled.x == 20);
  }
  void project_preferences_publish_only_after_successful_open() {
    Project project;
    project.put("motion.scene","scene 1 Preferences\nentity hero\n Transform2D x=10\n");
    project.put("bad.scene","scene 1 Bad\nentity hero\n Transform2D\n Sprite asset=assets/missing\n");
    project.put("blit-project.json","{\"scene\":\"motion.scene\",\"render_fps\":30,\"motion_interpolation\":true}");
    CHECK(blit::set_render_rate(60));
    sdk::GameScene game(16);
    CHECK(game.open());
    CHECK(blit::render_rate()==30 && game.motion_interpolation());
    auto hero=game.world.find("hero");
    committed_update(1000,[&] {game.world.get<sdk::Transform2D>(hero)->x=30;});
    sdk::Transform2D sampled;
    CHECK(game.sample_render_transform(hero,1015,sampled) && sampled.x==20);
    const char *invalid[]={
      "{\"scene\":\"motion.scene\",\"render_fps\":0,\"motion_interpolation\":true}",
      "{\"scene\":\"motion.scene\",\"render_fps\":241,\"motion_interpolation\":true}",
      "{\"scene\":\"motion.scene\",\"render_fps\":true,\"motion_interpolation\":true}",
      "{\"scene\":\"motion.scene\",\"render_fps\":\"30\",\"motion_interpolation\":true}",
      "{\"scene\":\"motion.scene\",\"render_fps\":30,\"motion_interpolation\":\"true\"}",
      "{\"scene\":\"motion.scene\",\"render_fps\":30,\"motion_interpolation\":1}",
      "{\"scene\":\"missing.scene\",\"render_fps\":60,\"motion_interpolation\":false}",
      "{\"scene\":\"bad.scene\",\"render_fps\":60,\"motion_interpolation\":false}"
    };
    for(const auto *manifest:invalid) {
      project.put("blit-project.json",manifest);
      CHECK(!game.open());
      CHECK(game.world.alive(hero) && game.world.get<sdk::Transform2D>(hero)->x==30);
      CHECK(blit::render_rate()==30 && game.motion_interpolation());
      CHECK(game.sample_render_transform(hero,1015,sampled) && sampled.x==20);
    }
    project.put("blit-project.json","{\"scene\":\"motion.scene\",\"render_fps\":60,\"motion_interpolation\":false}");
    CHECK(game.open());
    CHECK(!game.world.alive(hero));
    hero=game.world.find("hero");
    CHECK(blit::render_rate()==60 && !game.motion_interpolation());
    CHECK(game.sample_render_transform(hero,1015,sampled) && sampled.x==10);
    // Preparing a newly enabled mode for a failed load must roll back the hook.
    project.put("blit-project.json","{\"scene\":\"missing.scene\",\"render_fps\":30,\"motion_interpolation\":true}");
    CHECK(!game.open());
    CHECK(game.world.alive(hero) && blit::render_rate()==60 && !game.motion_interpolation());
  }
}

namespace {
  std::string test_tone() {
    std::string result="RIFF";
    const auto le=[&](uint32_t n,unsigned count) { for(unsigned i=0;i<count;++i) result+=char(n>>(8*i)); };
    le(42,4);result+="WAVEfmt ";le(16,4);le(1,2);le(1,2);
    le(22050,4);le(44100,4);le(2,2);le(16,2);
    result+="data";le(6,4);le(1024,2);le(1024,2);le(1024,2);
    return result;
  }

  void authored_audio_follows_the_listener_and_a_sealed_room() {
    Project project;
    project.put("assets/tone.wav",test_tone());
    project.put("motion.scene","scene 1 Sound\nentity camera\n Transform3D z=8\n Camera3D far_plane=30\n"
      "entity room_a\n Transform3D z=6\n Zone3D half_x=4 half_y=3 half_z=3\n"
      "entity room_b\n Transform3D z=-2\n Zone3D half_x=4 half_y=3 half_z=3\n AudioZone3D occlusion_damp=.25\n"
      "entity door\n Transform3D z=1.5\n Portal3D zone_a=@room_a zone_b=@room_b width=2 height=2\n"
      "entity tone\n Transform3D x=2 z=-2\n"
      " AudioEmitter3D clip=assets/tone.wav loop=true play_on_start=true min_distance=11 max_distance=13\n"
      "entity cue\n Transform3D\n AudioEmitter3D clip=assets/tone.wav spatial=false volume=.5\n");
    sdk::GameScene game{16};
    sdk::GameScene3D view{game};
    CHECK(game.open());
    auto &scene=view.scene();
    const auto tone=game.world.find("tone"),cue=game.world.find("cue");
    const auto allocations_before=allocations;
    CHECK(blit::is_audio_playing());
    const auto open=blit::get_stereo_audio_frame();
    CHECK(open.right==1024 && open.left>0 && open.left<open.right);
    CHECK(int(blit::get_audio_frame())-32768==1024);
    CHECK(allocations==allocations_before);
    auto *door=game.world.get<sdk::Portal3D>(game.world.find("door"));
    auto *position=game.world.get<sdk::Transform3D>(tone);
    CHECK(door && position);
    const auto advance=[&] { clock_time+=10;view.update(clock_time-10); };
    door->open=false;
    advance();
    CHECK(!scene.zone_visible(game.world.find("room_b")));
    const auto closed=blit::get_stereo_audio_frame();
    CHECK(closed.right==256 && closed.left>0 && closed.left<closed.right);
    door->open=true;
    position->x=-2;
    advance();
    const auto left=blit::get_stereo_audio_frame();
    CHECK(left.left==open.right && left.right==open.left);
    position->z=-8;
    advance();
    const auto far=blit::get_stereo_audio_frame();
    CHECK(far.left==0 && far.right==0);
    CHECK(scene.play_audio(cue));
    for(int i=0;i<3;++i) {
      const auto both=blit::get_stereo_audio_frame();
      CHECK(both.left==512 && both.right==512);
    }
    CHECK(scene.stop_audio(tone));
    CHECK(!blit::is_audio_playing());
    CHECK(!scene.play_audio(game.world.find("door")));
    position->z=-2;
    advance();
    CHECK(scene.play_audio(tone));
    project.put("motion.scene","scene 1 Missing\nentity tone\n Transform3D\n AudioEmitter3D clip=assets/gone.wav\n");
    CHECK(!game.open());
    CHECK(blit::get_stereo_audio_frame().left==1024);
    project.put("motion.scene","scene 1 Silent\nentity camera\n Transform3D z=8\n Camera3D\n");
    CHECK(game.open());
    CHECK(!blit::is_audio_playing());
    CHECK(blit::get_stereo_audio_frame().left==0);
  }

  void the_project_chooses_how_3d_frames_are_made() {
    Project project;
    const std::string camera = "scene 1 Modes\nentity camera\n Transform3D z=5\n Camera3D\n";
    project.put("motion.scene", camera + "entity box\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n");
    sdk::GameScene game{16};
    sdk::GameScene3D view{game};
    const blit::Size size{sdk::Renderer3D::screen_width(), sdk::Renderer3D::screen_height()};
    sdk::Error3D error;
    Frame shown(size), before(size), after(size);
    const auto mode = [&](const char *name) {
      project.put("blit-project.json", std::string("{\"scene\":\"motion.scene\",\"frame_mode\":\"") + name + "\"}");
      return game.open();
    };
    const auto move = [&] {
      game.world.get<sdk::Transform3D>(game.world.find("box"))->x = 1;
      CHECK(view.render(after.surface, error) && after.pixels != before.pixels);
    };

    // A project without the setting draws directly: each frame shows the world as it is.
    CHECK(game.open() && view.frame_mode() == sdk::ReprojectionMode3D::Off);
    CHECK(view.render(before.surface, error));
    move();
    CHECK(view.render_or_report(shown.surface) && shown.pixels == after.pixels);

    // Overlap shows each picture one frame later, unchanged.
    CHECK(mode("overlap") && view.frame_mode() == sdk::ReprojectionMode3D::Overlap);
    CHECK(view.render_or_report(shown.surface) && shown.pixels == before.pixels);
    move();
    CHECK(view.render_or_report(shown.surface));
    CHECK(shown.pixels == (sdk::Reprojection3D::available() ? before.pixels : after.pixels));
    CHECK(view.render_or_report(shown.surface) && shown.pixels == after.pixels);
    // The game can change it while it runs.
    view.set_frame_mode(sdk::ReprojectionMode3D::Off);
    game.world.get<sdk::Transform3D>(game.world.find("box"))->x = 0;
    CHECK(view.render_or_report(shown.surface) && shown.pixels == before.pixels);

    // A wrong value keeps the running game and its mode.
    CHECK(!mode("fast") && view.frame_mode() == sdk::ReprojectionMode3D::Off);

    // A render thread cannot draw a rope, so the scene is drawn directly instead of failing.
    project.put("motion.scene", camera + "entity rope\n Rope3D start_y=1 end_y=-1\n");
    CHECK(mode("always") && view.render(before.surface, error));
    CHECK(view.render_or_report(shown.surface) && shown.pixels == before.pixels);
  }

  void an_effects_sound_plays_when_its_clock_reaches_it() {
    Project project;
    project.put("assets/tone.wav", test_tone());
    project.put("assets/hit.audio.json", R"({"hit":"assets/tone.wav"})");
    project.put("assets/hit.vfx3d.json", R"({"name":"Hit","duration_ms":100,"loop":true,"audio":"assets/hit.audio.json","cues":[{"at_ms":50,"cue":"hit"}]})");
    project.put("motion.scene", "scene 1 Hit\nentity camera\n Transform3D z=5\n Camera3D\nentity hit\n Transform3D\n Vfx3D asset=assets/hit.vfx3d.json playing=false\n");
    sdk::AudioCues::set_native_output_available(true);
    sdk::GameScene game{16};
    sdk::GameScene3D view{game};
    CHECK(game.open());
    // Each sample of the cue that plays; 0 when none does.
    const auto heard = [&](unsigned ms) {
      for(unsigned i = 0; i < ms; i += 10) view.update(clock_time += 10);
      const int first = int(blit::get_audio_frame()) - 32768;
      for(int i = 0; i < 4; ++i) (void)blit::get_audio_frame();
      return first;
    };
    CHECK(heard(200) == 0);
    const auto hit = view.scene().play_effect(game.world.find("hit"));
    CHECK(hit);
    CHECK(heard(40) == 0);
    CHECK(heard(20) == 1024);
    CHECK(heard(80) == 0);
    CHECK(heard(20) == 1024);
    CHECK(view.scene().stop_effect(hit));
    CHECK(heard(300) == 0);
    // A cue the descriptor does not have is found when the scene loads.
    project.put("assets/hit.audio.json", R"({"miss":"assets/tone.wav"})");
    CHECK(!game.open());
    CHECK(view.scene().play_effect(game.world.find("hit")));
    CHECK(heard(60) == 1024);
    sdk::AudioCues::set_native_output_available(false);
  }

  void the_projects_mipmaps_win_over_the_games_code() {
    Project project;
    project.put("motion.scene", "scene 1 Textures\nentity camera\n Transform3D z=5\n Camera3D\n"
      "entity wall\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json texture=assets/actor.png lighting=0\n");
    const auto open = [&](const char *setting, bool code) {
      project.put("blit-project.json", std::string("{\"scene\":\"motion.scene\"") + setting + "}");
      sdk::Scene3DConfig config;
      config.renderer.mipmaps = code;
      sdk::GameScene game{16};
      sdk::GameScene3D view{game, sdk::Scene3D(config).session()};
      CHECK(game.open());
      const bool used = view.scene().config().renderer.mipmaps;
      // The renderer keeps what it started with: another value waits for the next start of the game.
      CHECK(view.scene().set_mipmaps(used) && !view.scene().set_mipmaps(!used));
      project.put("blit-project.json", std::string("{\"scene\":\"motion.scene\",\"mipmaps\":") + (used ? "false" : "true") + "}");
      CHECK(game.open() && view.scene().config().renderer.mipmaps == used);
      return used;
    };
    CHECK(!open("", false) && open("", true));
    CHECK(open(",\"mipmaps\":true", false) && open(",\"mipmaps\":true", true));
    CHECK(!open(",\"mipmaps\":false", false) && !open(",\"mipmaps\":false", true));

    // A failed first open leaves the choice to the code again.
    sdk::Scene3DConfig config;
    config.renderer.mipmaps = true;
    sdk::GameScene game{16};
    sdk::GameScene3D view{game, sdk::Scene3D(config).session()};
    project.put("blit-project.json", "{\"scene\":\"missing.scene\",\"mipmaps\":false}");
    CHECK(!game.open());
    project.put("blit-project.json", "{\"scene\":\"motion.scene\"}");
    CHECK(game.open() && view.scene().config().renderer.mipmaps);
  }

  void authored_decal_is_reused_through_the_native_game() {
    Project project;
    project.put("motion.scene", "scene 1 Decal\nentity camera\n Transform3D z=5\n Camera3D\n"
      "entity mark\n Transform3D\n Decal3D texture=assets/actor.png visible=false width=2 height=2\n");
    sdk::GameScene game{16};
    sdk::GameScene3D view{game};
    CHECK(game.open());
    const auto mark = game.world.find("mark");
    auto *decal = game.world.get<sdk::Decal3D>(mark);
    auto *pose = game.world.get<sdk::Transform3D>(mark);
    CHECK(decal && pose);
    Frame frame({sdk::Renderer3D::screen_width(), sdk::Renderer3D::screen_height()});
    sdk::Error3D error;
    CHECK(view.render(frame.surface, error));
    const auto hidden = frame.pixels;
    pose->x = .5f;
    decal->visible = true;
    CHECK(view.render(frame.surface, error));
    CHECK(frame.pixels != hidden);
    decal->visible = false;
    CHECK(view.render(frame.surface, error));
    CHECK(frame.pixels == hidden);
  }
}

int main() {
  an_effects_sound_plays_when_its_clock_reaches_it();
  authored_decal_is_reused_through_the_native_game();
  the_project_chooses_how_3d_frames_are_made();
  the_projects_mipmaps_win_over_the_games_code();
  authored_audio_follows_the_listener_and_a_sealed_room();
  rendering_samples_committed_updates_without_touching_simulation();
  reset_render_interpolation_snaps_to_the_current_pose();
  reload_and_travel_restart_history_and_failed_loads_keep_it();
  shared_3d_history_drives_render_hierarchy_camera_billboards_and_picking();
  unchanged_local_poses_follow_sampled_parents_and_live_reparenting();
  observer_budget_is_released_on_scene_destruction();
  project_preferences_publish_only_after_successful_open();
  std::puts("PASSED: real 2D/3D render interpolation and scene lifecycle");
}
