#include "../animation_preview.hpp"
#include "../../libs/game_scene/project_assets.hpp"
#include "check.hpp"

#include <graphics/surface.hpp>

#include <imgui.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <vector>

namespace {
  enum Bone { Hips, Spine, Arm, Leg };
  enum Object : uint32_t { Hero, Platform, Twin, Box };

  // The leg of "walk" stands at x = time. "aim" lifts the spine from 1 to 2 and also moves the leg, which the
  // upper body must not take over.
  constexpr const char *clips =
    R"({"version":1,"clips":[
    {"name":"walk","duration":1,"tracks":[{"bone":3,"keys":[[0,0,-1,0,0,0,0,1,1,1,1],[1,1,-1,0,0,0,0,1,1,1,1]]}]},
    {"name":"idle","duration":2,"tracks":[{"bone":3,"keys":[[0,-1,-1,0,0,0,0,1,1,1,1],[2,-1,-1,0,0,0,0,1,1,1,1]]}]},
    {"name":"aim","duration":0.5,"tracks":[{"bone":1,"keys":[[0,0,1,0,0,0,0,1,1,1,1],[0.5,0,2,0,0,0,0,1,1,1,1]]},
      {"bone":3,"keys":[[0,5,-1,0,0,0,0,1,1,1,1]]}]},
    {"name":"still","tracks":[{"bone":3,"keys":[[0,0.25,-1,0,0,0,0,1,1,1,1]]}]},
    {"name":"stranger","duration":1,"tracks":[{"bone":9,"keys":[[0,0,0,0,0,0,0,1,1,1,1]]}]}]})";

  void put(const std::filesystem::path &path, std::string_view text) {
    std::ofstream stream(path, std::ios::binary);
    stream << text;
    stream.close();
    CHECK(bool(stream));
  }
  bool near(float a, float b, float tolerance = 1e-4f) { return std::fabs(a - b) < tolerance; }

  // Two characters that share every file; the second one is scaled and stands on a moved and turned parent.
  struct View {
    editor::test::TemporaryFolder folder{"blit-animation-preview"};
    std::shared_ptr<sdk::ProjectAssets> assets;
    sdk::SceneDocument document{sdk::SceneLimits{}};
    std::unique_ptr<editor::PreviewSession3D> session = editor::create_preview_session3d(sdk::render_profiles3d.front());
    std::unique_ptr<editor::PreviewScene3D> scene = session->create_scene();
    editor::AnimationPreview preview;
    uint32_t selected = Hero;
    bool running = false;
    uint64_t stamp = 0;

    explicit View(const std::string &animator = "clip=walk") {
      std::filesystem::create_directory(folder.root / "assets");
      put(folder.root / "assets/red.material.json", R"({"version":1,"color":[255,0,0]})");
      put(folder.root / "assets/man.mesh.json",
          R"({"version":1,"vertices":[[-0.5,-1.5,0,0,0,1,0,1],[0.5,-1.5,0,0,0,1,1,1],[0.5,-0.5,0,0,0,1,1,0],[-0.5,-0.5,0,0,0,1,0,0]],)"
          R"("skin":[[3,255,3,0],[3,255,3,0],[3,255,3,0],[3,255,3,0]],"primitives":[{"indices":[0,1,2,0,2,3]}]})");
      put(folder.root / "assets/man.skel.json",
          R"({"version":1,"bones":[{"name":"hips"},{"name":"spine","parent":0,"rest":[0,1,0,0,0,0,1,1,1,1]},)"
          R"({"name":"arm","parent":1,"rest":[1,0,0,0,0,0,1,1,1,1]},{"parent":0,"rest":[0,-1,0,0,0,0,1,1,1,1]}]})");
      put(folder.root / "assets/man.anim3d.json", clips);
      assets = std::make_shared<sdk::ProjectAssets>(folder.root);
      load(animator);
    }
    void load(const std::string &animator) {
      const std::string character = "  MeshRenderer3D mesh=assets/man.mesh.json material=assets/red.material.json lighting=0\n"
        "  Animator3D skeleton=assets/man.skel.json animations=assets/man.anim3d.json " + animator + "\n";
      sdk::SceneError error;
      CHECK(sdk::read_scene(document, "scene 1 Cast\nentity hero\n  Transform3D\n" + character +
        "entity platform\n  Transform3D x=10 rotation_y=0.70710678 rotation_w=0.70710678\n"
        "entity twin\n  Transform3D y=3 scale_x=2 scale_y=2 scale_z=2\n  Parent3D parent=@platform\n" + character +
        "entity box\n  Transform3D\n", "cast.scene", {}, error));
      CHECK(scene->prepare(document, assets, error));
      scene->finish(true);
    }
    bool update(float seconds = 0) {
      return preview.update(scene.get(), selected, document.objects()[selected].key, stamp, running, seconds);
    }
    sdk::Vec3D joint(uint32_t object, int bone) {
      sdk::PreviewRig3D rig;
      CHECK(scene->preview_rig(object, rig));
      sdk::Affine3D palette[sdk::skeleton3d_max_bones], world[sdk::skeleton3d_max_bones];
      CHECK(rig.player->palette({}, palette, world));
      return {world[bone].m[3], world[bone].m[7], world[bone].m[11]};
    }
    float leg(uint32_t object = Hero) { return joint(object, Leg).x; }
    std::vector<uint16_t> picture() {
      const auto size = session->size();
      std::vector<uint16_t> pixels(size_t(size.width) * size.height);
      blit::Surface surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(size.width, size.height));
      sdk::Camera3DValue camera;
      camera.position = {0, 0, 6};
      sdk::Error3D error;
      CHECK(scene->render(surface, error, &camera));
      return pixels;
    }
  };

  void distant_textures_look_as_the_project_chose() {
    editor::test::TemporaryFolder folder{"blit-preview-mipmaps"};
    std::filesystem::create_directory(folder.root / "assets");
    // The floor tiles of a new 3D project.
    constexpr unsigned char tiles[] = {
      0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,0x00,0x00,0x00,0x10,0x00,0x00,0x00,0x10,
      0x01,0x03,0x00,0x00,0x00,0x25,0x3d,0x6d,0x22,0x00,0x00,0x00,0x06,0x50,0x4c,0x54,0x45,0xce,0xc6,0xb4,0xa6,0xac,0xa0,0x73,
      0x51,0x73,0x62,0x00,0x00,0x00,0x15,0x49,0x44,0x41,0x54,0x78,0xda,0x63,0x60,0xf8,0xcf,0xc4,0xc0,0x80,0x89,0x18,0xfe,0x33,
      0x60,0x15,0x07,0x00,0x47,0x8b,0x02,0x1b,0x0d,0x96,0x7e,0xa3,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82};
    put(folder.root / "assets/tiles.png", std::string_view(reinterpret_cast<const char *>(tiles), sizeof(tiles)));
    put(folder.root / "assets/floor.mesh.json", R"({"version":1,"vertices":[[-40,0,-40,0,1,0,0,0],[-40,0,40,0,1,0,0,80],)"
      R"([40,0,40,0,1,0,80,80],[40,0,-40,0,1,0,80,0]],"primitives":[{"indices":[0,1,2,0,2,3]}]})");
    const auto picture = [&](bool mipmaps) {
      const auto session = editor::create_preview_session3d(sdk::render_profiles3d.front(), mipmaps);
      const auto scene = session->create_scene();
      sdk::SceneDocument document{sdk::SceneLimits{}};
      sdk::SceneError problem;
      CHECK(sdk::read_scene(document, "scene 1 Floor\nentity floor\n  Transform3D\n  MeshRenderer3D mesh=assets/floor.mesh.json "
        "texture=assets/tiles.png lighting=0\n", "floor.scene", {}, problem));
      CHECK(scene->prepare(document, std::make_shared<sdk::ProjectAssets>(folder.root), problem));
      scene->finish(true);
      const auto size = session->size();
      std::vector<uint16_t> pixels(size_t(size.width) * size.height);
      blit::Surface surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(size.width, size.height));
      sdk::Camera3DValue camera;
      camera.position = {0, 2, 0};
      camera.target = {0, 1, -6};
      sdk::Error3D error;
      CHECK(scene->render(surface, error, &camera));
      return pixels;
    };
    const auto raw = picture(false);
    CHECK(raw == picture(false) && raw != picture(true));
  }

  void a_clip_plays_loops_and_stops_like_in_the_game() {
    View view;
    view.update(.02f);
    CHECK(!view.preview.playing() && !view.update(.02f) && view.leg() == 0);
    const auto first = view.picture();
    view.preview.play(true);
    for(int i = 0; i < 6; ++i) CHECK(view.update(.05f));
    CHECK(near(view.leg(), .3f) && view.picture() != first);
    // The twin has the same files and stands where it stood.
    CHECK(view.leg(Twin) == 0);
    for(int i = 0; i < 16; ++i) view.update(.05f);
    CHECK(near(view.leg(), .1f) && view.preview.playing());
    // A view that was hidden does not jump.
    view.update(30);
    CHECK(near(view.leg(), .2f));
    view.preview.set_loop(false);
    for(int i = 0; i < 20; ++i) view.update(.05f);
    CHECK(view.leg() == 1 && !view.preview.playing() && !view.update(.05f));
    view.preview.play(true);
    view.update(.05f);
    CHECK(near(view.leg(), .05f));
  }

  void the_slider_and_single_frames_move_the_pose() {
    View view;
    view.update();
    CHECK(view.preview.length() == 1);
    view.preview.seek(.5f);
    CHECK(view.update() && near(view.leg(), .5f) && !view.update());
    view.preview.seek(1);
    view.update();
    CHECK(view.leg() == 1);
    view.preview.seek(.5f);
    view.update();
    view.preview.play(true);
    view.preview.step(1);
    CHECK(view.update(.05f) && !view.preview.playing() && near(view.leg(), .5f + 1.0f / 30));
    view.preview.step(-2);
    view.update();
    CHECK(near(view.leg(), .5f - 1.0f / 30));
    // Back past the start comes out at the end of a clip that loops.
    view.preview.seek(0);
    view.preview.step(-1);
    view.update();
    CHECK(near(view.leg(), 1 - 1.0f / 30));
  }

  void clips_without_a_length_hold_their_pose() {
    View view;
    view.update();
    view.preview.choose_clip("still");
    view.preview.play(true);
    CHECK(view.update(.05f) && view.leg() == .25f && view.preview.length() == 0 && !view.preview.playing() && !view.update(.05f));
    view.preview.choose_clip(std::string());
    CHECK(view.update() && view.leg() == 0 && view.preview.length() == 0 && view.preview.message().empty());
  }

  void a_clip_for_another_skeleton_is_refused_and_the_rest_still_works() {
    View view;
    view.update();
    view.preview.seek(.5f);
    view.update();
    view.preview.choose_clip("stranger");
    view.preview.play(true);
    view.update(.05f);
    CHECK(!view.preview.message().empty() && !view.preview.playing() && view.leg() == 0);
    view.picture();
    view.preview.choose_clip("idle");
    view.update();
    CHECK(view.preview.message().empty() && view.leg() == -1);
  }

  // The same change, stepped the way the game steps it: 100 times a second.
  void a_change_between_clips_looks_as_in_the_game() {
    View view("clip=walk fade_seconds=0.2");
    view.update();
    view.preview.blend_to("idle");
    view.update();
    sdk::PreviewRig3D rig;
    CHECK(view.scene->preview_rig(Twin, rig));
    auto game = *rig.player;
    CHECK(game.play(sdk::AnimationPart3D::Body, sdk::find_clip3d(*rig.animations, "walk")));
    for(int i = 0; i < 50; ++i) game.advance(.01f);
    CHECK(game.play(sdk::AnimationPart3D::Body, sdk::find_clip3d(*rig.animations, "idle"), {1, true, .2f}));
    sdk::Affine3D palette[sdk::skeleton3d_max_bones], world[sdk::skeleton3d_max_bones];
    for(int i = 1; i < 20; ++i) {
      game.advance(.01f);
      view.preview.seek(.5f + float(i) * .01f);
      view.update();
      CHECK(game.palette({}, palette, world) && near(view.leg(), world[Leg].m[3], 1e-3f));
      if(i == 10) CHECK(near(view.leg(), (.6f - 1) / 2, 1e-3f));
    }
    view.preview.seek(.4f);
    view.update();
    CHECK(near(view.leg(), .4f));
    view.preview.seek(.8f);
    view.update();
    CHECK(view.leg() == -1);
    // Played to the end, it starts again with the first clip.
    view.preview.seek(view.preview.length());
    view.preview.play(true);
    view.update(.05f);
    CHECK(near(view.leg(), .05f, 1e-3f));
  }

  void the_upper_body_plays_its_own_clip_over_the_body() {
    View view("clip=walk upper_clip=aim upper_bone=spine");
    view.update();
    view.preview.play(true);
    for(int i = 0; i < 6; ++i) view.update(.1f);
    // Each clip runs on its own clock: the body at 0.6, the upper body in its second turn at 0.1.
    CHECK(near(view.leg(), .6f, 1e-3f) && near(view.joint(Hero, Spine).y, 1.2f, 1e-3f) && near(view.joint(Hero, Arm).y, 1.2f, 1e-3f));
    CHECK(view.preview.upper_bones() == (1u << Spine | 1u << Arm));
    view.preview.seek(.3f);
    view.update();
    CHECK(near(view.leg(), .3f) && near(view.joint(Hero, Spine).y, 1.6f, 1e-3f));
    view.preview.choose_upper_clip(std::string());
    view.update();
    CHECK(near(view.leg(), .3f) && view.joint(Hero, Spine).y == 1);
    // With the body at rest, the slider follows the upper body.
    view.preview.choose_clip(std::string());
    view.preview.choose_upper_clip("aim");
    view.update();
    CHECK(view.preview.length() == .5f);
    view.preview.seek(.25f);
    view.update();
    CHECK(view.leg() == 0 && near(view.joint(Hero, Spine).y, 1.5f));
  }

  void another_selection_a_new_file_and_a_running_game_start_over() {
    View view;
    const auto move = [&] {
      view.update();
      view.preview.seek(.5f);
      view.update();
      CHECK(near(view.leg(), .5f));
    };
    move();
    view.selected = Box;
    CHECK(view.update() && view.leg() == 0 && view.preview.message().empty() && view.preview.controls_height() == 0);
    CHECK(!view.update(1));
    view.selected = Hero;
    move();
    view.running = true;
    CHECK(view.update() && view.leg() == 0 && !view.preview.message().empty());
    view.running = false;
    move();
    ++view.stamp;
    CHECK(view.update() && view.leg() == 0);
    move();
    // An edit prepares the scene again. The preview carries on and uses the new values.
    view.load("clip=idle");
    view.update();
    CHECK(view.leg() == -1 && view.preview.state().time == .5f && view.preview.length() == 2);
    view.load("clip=walk enabled=false");
    view.update();
    CHECK(view.leg() == 0 && !view.preview.playing() && !view.preview.message().empty());
    // A scene that cannot be shown has its own message.
    CHECK(!view.preview.update(nullptr, Hero, "hero", view.stamp, false, .1f) && view.preview.message().empty());
  }

  void a_hit_lands_on_the_chosen_bone_in_the_characters_own_space() {
    View view("clip=walk upper_bone=spine");
    view.selected = Twin;
    view.update();
    // The twin's parent turns its x to the world's -z.
    auto hit = view.preview.hit(*view.scene, Twin, {0, 0, -3});
    CHECK(hit && hit->bone == "spine" && hit->point.y == 1 && near(hit->direction.x, 1) && near(hit->direction.z, 0));
    // A running game keeps the skeleton, in the saved pose, so another bone can be clicked.
    view.running = true;
    view.preview.show_skeleton(true);
    view.update();
    view.preview.play(true);
    view.preview.seek(.5f);
    view.update(.05f);
    CHECK(view.leg(Twin) == 0 && !view.preview.playing());
    editor::view3d::Frame frame;
    frame.camera.position = {18, 5, -2};
    frame.camera.target = {10, 5, -2};
    frame.size = {400, 400};
    view.preview.hover(frame, {200, 200}, true);
    CHECK(view.preview.click());
    hit = view.preview.hit(*view.scene, Twin, {0, 0, -3});
    CHECK(hit && hit->bone == "arm" && hit->point.x == 1 && hit->point.y == 1);
    // The click belongs to the twin alone. Without an upper body the middle of the hero is hit.
    CHECK(view.preview.hit(*view.scene, Hero, {0, 0, -3})->bone == "spine");
    view.load("clip=walk");
    CHECK(view.preview.hit(*view.scene, Hero, {0, 0, -3})->bone == "hips");
    CHECK(!view.preview.hit(*view.scene, Box, {0, 0, -3}));
  }

  void the_bone_under_the_mouse_is_found_on_any_character() {
    View view("clip=walk upper_bone=spine");
    const ImVec2 size{400, 400};
    const auto aim_at = [&](uint32_t object, sdk::Vec3D target, sdk::Vec3D eye) {
      view.selected = object;
      view.update();
      editor::view3d::Frame frame;
      frame.camera.position = eye;
      frame.camera.target = target;
      frame.top = {0, 0};
      frame.size = size;
      view.preview.hover(frame, {200, 200}, true);
      return view.preview.hovered_bone();
    };
    CHECK(aim_at(Hero, {0, 1, 0}, {0, 1, 8}) == -1);
    view.preview.show_skeleton(true);
    CHECK(aim_at(Hero, {0, 1, 0}, {0, 1, 8}) == Spine);
    CHECK(view.preview.click() && view.preview.highlighted_bones() == (1u << Spine | 1u << Arm));
    // Between two joints it is the upper one of them, and past the last joint the last bone.
    CHECK(aim_at(Hero, {.5f, 1, 0}, {.5f, 1, 8}) == Spine);
    CHECK(aim_at(Hero, {1.3f, 1, 0}, {1.3f, 1, 8}) == Arm);
    CHECK(aim_at(Hero, {3, 3, 0}, {3, 3, 8}) == -1);
    CHECK(!view.preview.click() && view.preview.highlighted_bones() == 0);
    // The twin is twice as large and its parent turns its x to -z: the arm ends at 10, 5, -2.
    CHECK(aim_at(Twin, {10, 5, -2}, {18, 5, -2}) == Arm);
    // A name in the inspector lights up once, also without the skeleton, and only on its own entity.
    view.preview.show_skeleton(false);
    view.preview.point_at_bone(Hero, "spine");
    view.update();
    CHECK(view.preview.highlighted_bones() == 0);
    view.preview.point_at_bone(Twin, "spine");
    view.update();
    CHECK(view.preview.highlighted_bones() == (1u << Spine | 1u << Arm));
    view.preview.point_at_bone(Twin, "tail");
    view.update();
    CHECK(view.preview.highlighted_bones() == 0);
  }
}

int main() {
  ImGui::CreateContext();
  auto &io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {800, 600};
  io.Fonts->Build();
  ImGui::NewFrame();
  distant_textures_look_as_the_project_chose();
  a_clip_plays_loops_and_stops_like_in_the_game();
  the_slider_and_single_frames_move_the_pose();
  clips_without_a_length_hold_their_pose();
  a_clip_for_another_skeleton_is_refused_and_the_rest_still_works();
  a_change_between_clips_looks_as_in_the_game();
  the_upper_body_plays_its_own_clip_over_the_body();
  another_selection_a_new_file_and_a_running_game_start_over();
  the_bone_under_the_mouse_is_found_on_any_character();
  a_hit_lands_on_the_chosen_bone_in_the_characters_own_space();
  ImGui::EndFrame();
  ImGui::DestroyContext();
  std::puts("Animation preview tests passed");
  return EXIT_SUCCESS;
}
