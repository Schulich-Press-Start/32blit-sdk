#include "../three_d_variant.hpp"
#include "../three_d_zone_overlay.hpp"
#include "../../libs/game_scene/project_assets.hpp"
#include "check.hpp"

#include <graphics/surface.hpp>

#include <imgui.h>

#include <algorithm>
#include <cmath>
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

  // Every size has its own render frame, but all of them share the effect kernels. The view's shape is the
  // dock panel's, not the picture's.
  void every_size_draws_the_sky_its_flare_and_rain() {
    Project project;
    for(const auto size : sdk::render_profiles3d) {
      const auto session = editor::create_preview_session3d(size);
      CHECK(session);
      const auto scene = session->create_scene();
      const auto draw = [&](const char *around) {
        const std::string text = std::string("scene 1 Around\nentity camera\n  Transform3D z=5\n  Camera3D far_plane=20\nentity around\n") + around;
        sdk::SceneDocument document{sdk::SceneLimits{}};
        sdk::SceneError error;
        CHECK(sdk::read_scene(document, text, "around.scene", {}, error));
        CHECK(scene->prepare(document, project.assets, error));
        scene->finish(true);
        sdk::Camera3DValue camera;
        camera.position = {0, 0, 5};
        camera.aspect_ratio = 2.5f;
        Image image(size);
        sdk::Error3D render_error;
        CHECK(scene->render(image.surface, render_error, &camera));
        return image.pixels;
      };
      const auto sky = draw("  Sky3D time=17.2 clouds=0\n"), flare = draw("  Sky3D time=17.2 clouds=0 lens_flare=1\n");
      const auto rain = draw("  Sky3D time=17.2 clouds=0\n  Weather3D amount=1\n");
      size_t lit = 0, wet = 0;
      for(size_t i = 0; i < sky.size(); ++i) {
        lit += flare[i] != sky[i];
        wet += rain[i] != sky[i];
      }
      CHECK(lit > sky.size() / 50 && wet > sky.size() / 400);
    }
  }

  // The view has no running game, yet the shadow has to find the floor and follow a dragged entity. The
  // view's shape is the dock panel's, not the picture's.
  void every_size_shows_a_round_shadow_that_follows_its_entity() {
    Project project;
    sdk::SceneDocument document{sdk::SceneLimits{}};
    sdk::SceneError error;
    CHECK(sdk::read_scene(document,
      "scene 1 Shadow\n"
      "entity floor\n  Transform3D rotation_x=-0.7071068 rotation_w=0.7071068 scale_x=4 scale_y=4\n"
      "  MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json lighting=0\n"
      "entity ground\n  Transform3D y=-0.5\n  Collider3D size_x=8 size_y=1 size_z=8\n"
      "entity hero\n  Transform3D y=10\n  RoundShadow3D radius=1 opacity=0.9\n"
      "entity camera\n  Transform3D z=5\n  Camera3D far_plane=20\n", "shadow.scene", {}, error));
    for(const auto size : sdk::render_profiles3d) {
      const auto session = editor::create_preview_session3d(size);
      CHECK(session);
      const auto scene = session->create_scene();
      CHECK(scene->prepare(document, project.assets, error));
      scene->finish(true);
      sdk::Camera3DValue camera;
      camera.position = {0, 4, 5};
      camera.far_plane = 20;
      camera.aspect_ratio = 2;
      Image image(size);
      sdk::Error3D render_error;
      const auto render_at = [&](float x, float y) {
        sdk::Transform3DValue pose;
        pose.position = {x, y, 0};
        CHECK(scene->preview_transform(2, pose, render_error));
        CHECK(scene->render(image.surface, render_error, &camera));
      };
      // Ten metres up is above max_height, so this is the floor without a shadow.
      render_at(0, 10);
      const auto bare = image.pixels;
      const auto darkness_at = [&](float x, float y) {
        render_at(x, y);
        int left = 0, right = 0;
        for(int row = 0; row < size.height; ++row)
          for(int column = 0; column < size.width; ++column) {
            const int lost = (bare[size_t(row) * size.width + column] & 31) - (image.at(column, row) & 31);
            CHECK(lost >= 0);
            (column < size.width / 2 ? left : right) += lost;
          }
        return std::pair{left, right};
      };
      const auto on_left = darkness_at(-2, 0), on_right = darkness_at(2, 1);
      CHECK(on_left.first > int(image.pixels.size() / 50) && on_left.second == 0);
      CHECK(on_right.second > 0 && on_right.second < on_left.first && on_right.first == 0);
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

  // The editor frames a beam or water by these corners and selects it by this pick, from any side and also
  // where the beam has faded out.
  void beams_and_water_can_be_framed_and_selected() {
    Project project;
    sdk::SceneError error;
    CHECK(sdk::read_scene(project.document,
      "scene 1 Surfaces\nentity beam\n  Transform3D y=3\n  LightBeam3D strength=1\n"
      "entity pond\n  Transform3D x=6\n  Water3D size_x=4 size_z=2\n", "surfaces.scene", {}, error));
    const auto session = editor::create_preview_session3d(sdk::render_profiles3d.front());
    const auto scene = session->create_scene();
    CHECK(scene->prepare(project.document, project.assets, error));
    scene->finish(true);
    sdk::Camera3DValue side, above;
    side.position = {0, 2, 6};
    side.target = {0, 2, 0};
    above.position = {0, 9, 0};
    above.target = {0, 0, 0};
    above.up = {0, 0, -1};
    for(const auto &camera : {side, above}) {
      sdk::Vec3D corner[4];
      CHECK(scene->billboard_corners(0, sdk::SceneBillboardKind3D::Beam, camera, corner));
      CHECK(std::fabs(corner[0].y) < 1e-4f && std::fabs(corner[3].y - 3) < 1e-4f);
      CHECK(scene->billboard_corners(1, sdk::SceneBillboardKind3D::Water, camera, corner));
      CHECK(corner[0].x == 4 && corner[2].x == 8 && corner[0].z == 1 && corner[2].z == -1);
      CHECK(!scene->billboard_corners(1, sdk::SceneBillboardKind3D::Beam, camera, corner));
      CHECK(!scene->billboard_corners(0, sdk::SceneBillboardKind3D::Water, camera, corner));
    }
    sdk::ScenePick3D hit;
    sdk::Error3D pick_error;
    CHECK(scene->pick(side, 50, 50, 100, 100, hit, pick_error) && hit.document_index == 0);
    CHECK(!scene->pick(above, 50, 50, 100, 100, hit, pick_error) && pick_error == sdk::Error3D::None);
    above.position.x = above.target.x = 6;
    CHECK(scene->pick(above, 50, 50, 100, 100, hit, pick_error) && hit.document_index == 1);
  }

  // Two rooms joined by one door, with a mesh each. The scene's own camera stands in room_a
  // facing -z, so the pass reaches room_b through the door; sealing the door must decline
  // room_b. The overlay's data source therefore reports the pass's own verdict, not a guess.
  constexpr const char *zone_scene_text =
    "scene 1 Zones\n"
    "entity camera\n  Transform3D z=8\n  Camera3D far_plane=40\n"
    "entity sun\n  Transform3D\n  Light3D intensity=1\n"
    "entity room_a\n  Transform3D z=6\n  Zone3D half_x=4 half_y=3 half_z=3\n"
    "entity room_b\n  Transform3D z=-2\n  Zone3D half_x=4 half_y=3 half_z=3\n"
    "entity door\n  Transform3D z=1.5\n  Portal3D zone_a=@room_a zone_b=@room_b width=2 height=2\n"
    "entity wall\n  Transform3D x=-3 z=3 scale_x=.25 scale_y=.25\n"
    "  MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
    "entity target\n  Transform3D x=1.5 z=-2 scale_x=.25 scale_y=.25\n"
    "  MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n";

  struct ZoneProject {
    TemporaryFolder folder{"blit-editor-zones"};
    std::shared_ptr<sdk::ProjectAssets> assets;
    sdk::SceneDocument document{sdk::SceneLimits{}};
    ZoneProject() {
      std::filesystem::create_directory(folder.root / "assets");
      put(folder.root / "assets/quad.mesh.json",
          "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],"
          "[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}");
      put(folder.root / "assets/red.material.json", "{\"version\":1,\"color\":[255,0,0]}");
      assets = std::make_shared<sdk::ProjectAssets>(folder.root);
      sdk::SceneError error;
      CHECK(sdk::read_scene(document, zone_scene_text, "rooms.scene", {}, error));
    }
  };

  void zone_debug_reports_rooms_doors_and_the_pass_verdict() {
    ZoneProject project;
    const auto session = editor::create_preview_session3d(sdk::render_profiles3d.front());
    CHECK(session);
    const auto view = session->create_scene();
    sdk::SceneError error;
    CHECK(view->prepare(project.document, project.assets, error));
    view->finish(true);
    Image image(session->size());
    sdk::Error3D render_error;
    CHECK(view->render(image.surface, render_error, nullptr));
    sdk::ZoneDebug3D boxes[8];
    // Rooms first, in the pass's order, then the door: two rooms and one opening.
    CHECK(view->zone_debug(nullptr, boxes, 8) == 3);
    // camera, sun, room_a, room_b, door, wall, target: the rooms are documents 2 and 3 and
    // the door is 4, so a tool can match each box to the entity the author selected.
    CHECK(boxes[0].zone && boxes[0].document_index == 2 && boxes[0].active);
    CHECK(boxes[1].zone && boxes[1].document_index == 3 && boxes[1].active);
    CHECK(!boxes[2].zone && boxes[2].document_index == 4 && boxes[2].active);
    // room_a is centred on z=6 with half extents 4,3,3 and no pose offset, so the reported box
    // is the exact box the pass culled by - the overlay can never show a room at a box the
    // renderer did not test.
    CHECK(boxes[0].low.x == -4.0f && boxes[0].high.x == 4.0f);
    CHECK(boxes[0].low.y == -3.0f && boxes[0].high.y == 3.0f);
    CHECK(boxes[0].low.z == 3.0f && boxes[0].high.z == 9.0f);
    // A supplied camera answers for that camera: a view beyond room_b looking away from the
    // door reaches no room at all, so room_a is declined for it.
    sdk::Camera3DValue elsewhere;
    elsewhere.position = {0, 0, -20};
    elsewhere.target = {0, 0, -30};
    elsewhere.near_plane = .01f;
    elsewhere.far_plane = 100;
    CHECK(view->zone_debug(&elsewhere, boxes, 8) == 3);
    CHECK(!boxes[0].active && !boxes[1].active);

    // Sealing a door is an authored edit, so the scene is re-authored and prepared again: the
    // far room is declined and the opening reports itself closed.
    std::string sealed_text{zone_scene_text};
    sealed_text = sealed_text.substr(0, sealed_text.find("width=2 height=2") + 16) + " open=false" +
                  sealed_text.substr(sealed_text.find("width=2 height=2") + 16);
    sdk::SceneDocument sealed{sdk::SceneLimits{}};
    CHECK(sdk::read_scene(sealed, sealed_text, "rooms.scene", {}, error));
    const auto reopened = session->create_scene();
    CHECK(reopened->prepare(sealed, project.assets, error));
    reopened->finish(true);
    // A scene that has never been drawn has no pass result cached yet, so the cached answer is
    // "everything"; the pass runs on the first render and is reported after it.
    CHECK(reopened->zone_debug(nullptr, boxes, 8) == 3);
    CHECK(boxes[0].active && boxes[1].active);
    Image sealed_image(session->size());
    CHECK(reopened->render(sealed_image.surface, render_error, nullptr));
    CHECK(reopened->zone_debug(nullptr, boxes, 8) == 3);
    CHECK(boxes[0].active && !boxes[1].active);
    CHECK(!boxes[2].zone && !boxes[2].active);
    // A scene with no zones reports nothing, so the overlay stays silent on an ordinary scene.
    const auto plain = session->create_scene();
    sdk::SceneDocument plain_document{sdk::SceneLimits{}};
    CHECK(sdk::read_scene(plain_document, scene_text, "plain.scene", {}, error));
    CHECK(plain->prepare(plain_document, project.assets, error));
    plain->finish(true);
    CHECK(plain->zone_debug(nullptr, boxes, 8) == 0);
  }

  // The wireframe belongs to the image rectangle: every command it queues is clipped to it, so
  // it cannot draw over the toolbar or the panels around the view. A view too small to project,
  // and a scene with no boxes, both have to queue nothing at all.
  void zone_overlay_stays_inside_the_image_and_says_nothing_when_there_is_nothing_to_show() {
    const sdk::ZoneDebug3D boxes[]{
      {true, 2, {-4, 3, 3}, {4, 9, 9}, true},
      {false, 4, {-1, -.5f, 1.4f}, {1, 1.5f, 2.4f}, false},
    };
    const editor::view3d::Frame view{
      {{-4, 8, 10}, {0, 6, 0}, {0, 1, 0}, 60.f, .01f, 100.f},
      {10, 10}, {200, 150},
    };
    const editor::view3d::Frame tiny{view.camera, {0, 0}, {10, 8}};
    int drew = 0, contained = 0, empty_view = 0, empty_boxes = 0;
    for(int pass = 0; pass < 2; ++pass) {
      ImGui::NewFrame();
      ImGui::SetNextWindowPos({0, 0});
      ImGui::SetNextWindowSize({400, 300});
      ImGui::Begin("host", nullptr, ImGuiWindowFlags_NoDecoration);
      auto *list = ImGui::GetWindowDrawList();
      // Snapshot every command's length and clip, then require that the overlay's geometry
      // only ever lands inside commands clipped to the image rectangle. ImGui reuses the
      // trailing empty command when a clip rect changes, so "commands added after the call"
      // is the wrong thing to count; growth of an existing command is what to watch.
      struct Before { unsigned elem; ImVec4 clip; };
      std::vector<Before> previous;
      for(const auto &cmd : list->CmdBuffer) previous.push_back({cmd.ElemCount, cmd.ClipRect});
      const int vertices_before = list->VtxBuffer.Size;
      editor::draw_zone_overlay3d(list, view, boxes, 2, 3);
      if(list->VtxBuffer.Size > vertices_before) ++drew;
      for(size_t command = 0; command < list->CmdBuffer.size(); ++command) {
        const auto &cmd = list->CmdBuffer[command];
        const unsigned grown = command < previous.size() ? cmd.ElemCount - previous[command].elem : cmd.ElemCount;
        if(grown == 0) continue;
        const auto &clip = cmd.ClipRect;
        if(clip.x >= view.top.x && clip.y >= view.top.y &&
           clip.z <= view.top.x + view.size.x && clip.w <= view.top.y + view.size.y) ++contained;
      }
      // A view too small to project, and an empty box list, must both stay silent.
      const int after = list->CmdBuffer.Size;
      const int commands_after = after;
      editor::draw_zone_overlay3d(list, tiny, boxes, 2, 3);
      empty_view += list->CmdBuffer.Size - commands_after;
      editor::draw_zone_overlay3d(list, view, boxes, 0, 3);
      empty_boxes += list->CmdBuffer.Size - commands_after;
      ImGui::End();
      ImGui::Render();
    }
    CHECK(drew == 2);
    CHECK(contained == 2);
    CHECK(empty_view == 0 && empty_boxes == 0);
  }

  // The viewport plays effects although no game runs, and repeats one that plays once, so its author sees it.
  void particle_effects_play_in_an_authoring_view() {
    Project project;
    const auto size = sdk::render_profiles3d.front();
    const auto session = editor::create_preview_session3d(size);
    const auto scene = session->create_scene();
    const auto load = [&](const char *effect) {
      const std::string text = std::string("scene 1 Effects\nentity camera\n  Transform3D z=5\n  Camera3D\nentity boom\n  Transform3D\n") + effect;
      sdk::SceneDocument document{sdk::SceneLimits{}};
      sdk::SceneError error;
      CHECK(sdk::read_scene(document, text, "effects.scene", {}, error));
      CHECK(scene->prepare(document, project.assets, error));
      scene->finish(true);
    };
    const auto draw = [&] {
      Image image(size);
      sdk::Error3D error;
      CHECK(scene->render(image.surface, error, nullptr));
      return image.pixels;
    };
    load("  ParticleEmitter3D enabled=false\n");
    const auto empty = draw();
    load("  ParticleEmitter3D preset=4 loop=false\n");
    CHECK(draw() != empty);
    bool ended = false, repeated = false;
    for(int i = 0; i < 100; ++i) {
      CHECK(scene->preview_particles(50));
      const bool shown = draw() != empty;
      ended |= !shown;
      repeated |= ended && shown;
    }
    CHECK(ended && repeated);
    CHECK(scene->prepare(project.document, project.assets, *std::make_unique<sdk::SceneError>()));
    scene->finish(true);
    CHECK(!scene->preview_particles(50));
  }

  // The cone is drawn around what the light reaches: in front of the lamp, and only inside the image.
  void a_spot_cone_is_drawn_where_the_light_shines() {
    const editor::view3d::Frame view{{{0, 0, 10}, {0, 0, 0}, {0, 1, 0}, 60.f, .1f, 100.f}, {10, 10}, {200, 200}};
    sdk::SpotLight3DValue right, behind, bad;
    right.direction = {2, 0, 0};
    right.range = 4;
    behind.position = {0, 0, 30};
    behind.direction = {0, 0, 1};
    bad.angle = 0;
    ImGui::NewFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({400, 300});
    ImGui::Begin("host", nullptr, ImGuiWindowFlags_NoDecoration);
    auto *list = ImGui::GetWindowDrawList();
    const int before = list->VtxBuffer.Size;
    editor::draw_spot_cone3d(list, view, behind);
    editor::draw_spot_cone3d(list, view, bad);
    CHECK(list->VtxBuffer.Size == before);
    editor::draw_spot_cone3d(list, view, right);
    CHECK(list->VtxBuffer.Size > before);
    float low = 1000, high = 0;
    for(int i = before; i < list->VtxBuffer.Size; ++i) {
      low = std::min(low, list->VtxBuffer[i].pos.x);
      high = std::max(high, list->VtxBuffer[i].pos.x);
    }
    // From the lamp in the middle to the near side of the far ring, 3.76 metres right and 1.37 metres closer: 75 pixels.
    CHECK(low > 107 && low < 111 && high > 184 && high < 189);
    ImGui::End();
    ImGui::Render();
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
  // The overlay test needs a draw list, so a context with a display size and rasterized fonts;
  // the renderer tests never touch ImGui.
  ImGui::CreateContext();
  auto &io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.DisplaySize = {1840, 950};
  io.DeltaTime = 1.0f / 60.0f;
  unsigned char *pixels = nullptr;
  int width = 0, height = 0;
  io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
  every_supported_size_renders_at_its_compiled_size();
  every_size_draws_the_sky_its_flare_and_rain();
  beams_and_water_can_be_framed_and_selected();
  every_size_shows_a_round_shadow_that_follows_its_entity();
  zone_debug_reports_rooms_doors_and_the_pass_verdict();
  zone_overlay_stays_inside_the_image_and_says_nothing_when_there_is_nothing_to_show();
  a_spot_cone_is_drawn_where_the_light_shines();
  sessions_swap_through_sizes_and_back();
  particle_effects_play_in_an_authoring_view();
  unsupported_sizes_have_no_session();
  viewport_option_accepts_auto_and_supported_sizes_only();
  ImGui::DestroyContext();
  std::puts("3D render size variant tests passed");
  return EXIT_SUCCESS;
}
