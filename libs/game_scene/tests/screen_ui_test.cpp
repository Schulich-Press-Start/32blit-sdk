#include "screen_ui.hpp"
#include "scene_3d.hpp"
#include "project_assets.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"
#include "graphics/surface.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <new>
#include <vector>

namespace {
  size_t allocations = 0;
}

// Count every allocation in this program, so a test can assert a frame makes none.
void *operator new(std::size_t size) {
  ++allocations;
  if(void *memory = std::malloc(size ? size : 1)) return memory;
  throw std::bad_alloc();
}
void operator delete(void *memory) noexcept { std::free(memory); }
void operator delete(void *memory, std::size_t) noexcept { std::free(memory); }

namespace {
  [[noreturn]] void fail(const char *expression, int line) {
    std::fprintf(stderr, "screen_ui_test.cpp:%d: assertion failed: %s\n", line, expression);
    std::exit(EXIT_FAILURE);
  }
#define CHECK(expression) do { if(!(expression)) fail(#expression, __LINE__); } while(false)

  namespace fs = std::filesystem;

  // A 40x24 menu with a blue panel and one 16x16 button that covers the frame's center.
  constexpr const char *menu_layout =
    "{\"width\":40,\"height\":24,\"initial_focus\":\"go\",\"widgets\":["
    "{\"id\":\"back\",\"kind\":\"panel\",\"x\":0,\"y\":0,\"w\":40,\"h\":24,"
    "\"style\":{\"fill\":[0,0,255,255],\"border\":[0,0,255,255]}},"
    "{\"id\":\"go\",\"kind\":\"button\",\"x\":12,\"y\":4,\"w\":16,\"h\":16,\"text\":\"\"}]}";
  constexpr const char *front_layout =
    "{\"width\":40,\"height\":24,\"widgets\":["
    "{\"id\":\"front\",\"kind\":\"button\",\"x\":12,\"y\":4,\"w\":16,\"h\":16,\"text\":\"\"}]}";
  constexpr const char *world_layout =
    "{\"width\":16,\"height\":16,\"widgets\":["
    "{\"id\":\"world\",\"kind\":\"button\",\"x\":0,\"y\":0,\"w\":16,\"h\":16,\"text\":\"\"}]}";
  constexpr const char *mesh_json =
    "{\"version\":1,\"vertices\":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],"
    "[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],"
    "\"primitives\":[{\"indices\":[0,1,2,0,2,3]}]}";
  // A red backdrop filling the frame, a world-space panel at the screen center and a camera.
  const std::string world_entities =
    "entity backdrop\n Transform3D z=-2 scale_x=20 scale_y=20\n"
    " MeshRenderer3D mesh=assets/quad.mesh.json material=assets/red.material.json\n"
    "entity panel\n Transform3D\n Ui3D asset=assets/world.ui.json width=2 height=2 billboard=0\n"
    "entity camera\n Transform3D z=5\n Camera3D far_plane=20\n"
    "entity sun\n Transform3D\n Light3D intensity=1\n";

  struct Project {
    fs::path root;
    Project() {
      const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
      root = fs::temp_directory_path() / ("blit-screen-ui-" + std::to_string(stamp));
      CHECK(fs::create_directory(root));
      fs::create_directory(root / "assets");
      put("assets/quad.mesh.json", mesh_json);
      put("assets/red.material.json", "{\"version\":1,\"color\":[255,0,0]}");
      put("assets/menu.ui.json", menu_layout);
      put("assets/front.ui.json", front_layout);
      put("assets/world.ui.json", world_layout);
    }
    ~Project() { std::error_code ignored; fs::remove_all(root, ignored); }
    void put(const char *path, const std::string &text) {
      std::ofstream stream(root / path, std::ios::binary);
      stream << text;
      stream.close();
      CHECK(bool(stream));
    }
  };

  sdk::Scene3DConfig config() {
    sdk::Scene3DConfig result;
    result.renderer = {8, 8, 8, 64 * 1024, {0, 0, 0}};
    result.max_objects = 16;
    result.max_draws = 8;
    return result;
  }

  // The same staging a GameScene performs: 3D resources and screen layouts both
  // prepare before the World changes, and either failure cancels the load.
  struct Runtime {
    Project project;
    std::shared_ptr<sdk::ProjectAssets> assets;
    sdk::World world{16};
    sdk::ComponentPool<sdk::Name> names{world, 16};
    sdk::ComponentPool<sdk::ScreenUi> screen_uis{world, 16};
    sdk::ComponentPool<sdk::Transform3D> transforms{world, 16};
    sdk::ComponentPool<sdk::MeshRenderer3D> meshes{world, 16};
    sdk::ComponentPool<sdk::Camera3D> cameras{world, 16};
    sdk::ComponentPool<sdk::Light3D> lights{world, 16};
    sdk::ComponentPool<sdk::Motion3D> motions{world, 16};
    sdk::ComponentPool<sdk::Parent3D> parents{world, 16};
    sdk::ComponentPool<sdk::Sprite3D> sprites{world, 16};
    sdk::ComponentPool<sdk::Ui3D> panels{world, 16};
    sdk::ComponentPool<sdk::RigidBody3D> rigid_bodies{world, 16};
    sdk::ComponentPool<sdk::Collider3D> colliders{world, 16};
    sdk::ComponentPool<sdk::Velocity3D> velocities{world, 16};
    sdk::ComponentPool<sdk::Joint3D> joints{world, 16};
    sdk::ComponentPool<sdk::Rope3D> ropes{world, 16};
    sdk::ComponentPool<sdk::BuoyancyZone3D> buoyancy_zones{world, 16};
    sdk::Scene3D scene{config()};
    sdk::ScreenUiStack ui, staged_ui;
    sdk::SceneRuntime scenes;
    std::vector<std::shared_ptr<const std::string>> sources;
    sdk::SceneError error;

    Runtime() : assets(std::make_shared<sdk::ProjectAssets>(project.root)),
                scenes(world, {16, 160, 768, 4}, {this, read, finish, prepare, nullptr}) {}
    static bool read(void *context, std::string_view path, std::string_view &text) {
      auto &self = *static_cast<Runtime *>(context);
      try {
        self.sources.push_back(self.assets->text(path));
        text = *self.sources.back();
        return true;
      } catch(const sdk::ProjectAssetError &) { return false; }
    }
    static bool prepare(void *context, const sdk::SceneDocument &document, sdk::SceneError &error) {
      auto &self = *static_cast<Runtime *>(context);
      sdk::ScreenUiStack candidate;
      if(!candidate.load(document, nullptr, *self.assets, error)) return false;
      candidate.reserve(self.world.capacity());
      self.staged_ui = std::move(candidate);
      return self.scene.prepare(document, self.assets, error);
    }
    static void finish(void *context, bool success) noexcept {
      auto &self = *static_cast<Runtime *>(context);
      self.scene.finish(success, success ? &self.scenes : nullptr);
      if(success) self.ui = std::move(self.staged_ui);
      self.staged_ui = {};
      self.sources.clear();
    }
    bool load(const char *path, const std::string &screen_ui) {
      project.put(path, "scene 1 Menu\n" + world_entities + screen_ui);
      return scenes.load(path, error);
    }
    sdk::ScreenUi &menu(const char *name = "menu") { return *world.get<sdk::ScreenUi>(world.find(name)); }
  };

  struct Frame {
    std::vector<uint16_t> pixels;
    blit::Surface surface;
    Frame() : pixels(size_t(width()) * height()),
              surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, blit::Size(width(), height())) {}
    static int width() { return sdk::Renderer3D::render_width(); }
    static int height() { return sdk::Renderer3D::render_height(); }
    blit::Size size() const { return {width(), height()}; }
    void render(sdk::Scene3D &scene) {
      sdk::Error3D error;
      CHECK(scene.render(surface, error));
      CHECK(error == sdk::Error3D::None);
    }
    uint16_t at(int x, int y) const { return pixels[size_t(y) * width() + x]; }
  };
  // The SDK's RGB565 surface keeps red in the low five bits and blue in the high five.
  int red(uint16_t pixel) { return pixel & 31; }
  int blue(uint16_t pixel) { return pixel >> 11; }

  sdk::ScreenUiInput click(int x, int y, bool down) {
    sdk::ScreenUiInput input;
    input.pointer_active = true;
    input.pointer_down = down;
    input.pointer_x = x;
    input.pointer_y = y;
    return input;
  }
  sdk::ScreenUiInput menu_button() {
    sdk::ScreenUiInput input;
    input.menu = true;
    return input;
  }
  sdk::ScreenUiInput accept() {
    sdk::ScreenUiInput input;
    input.accept = true;
    return input;
  }

  void modal_menu_dims_and_draws_over_the_rendered_3d_frame() {
    Runtime runtime;
    CHECK(runtime.load("menu.scene", "entity menu\n ScreenUi asset=assets/menu.ui.json dim=128 "
                                     "visible=false modal=true menu_toggles=true\n"));
    Frame frame;
    frame.render(runtime.scene);
    const auto world_only = frame.pixels;
    CHECK(red(frame.at(2, 2)) > 20);
    runtime.ui.draw(runtime.world, frame.surface);
    CHECK(frame.pixels == world_only); // Hidden layouts draw nothing.
    CHECK(!runtime.ui.blocks_world(runtime.world));

    const auto opened = runtime.ui.update(runtime.world, frame.size(), menu_button());
    CHECK(runtime.menu().visible);
    CHECK(opened.consumed && opened.blocks_world && opened.activated.empty());

    frame.render(runtime.scene);
    runtime.ui.draw(runtime.world, frame.surface);
    // Outside the layout the whole 3D frame is darkened to about half, not replaced.
    const int lit = red(world_only[size_t(2) * Frame::width() + 2]), dimmed = red(frame.at(2, 2));
    CHECK(dimmed > 0 && dimmed < lit && std::abs(dimmed * 2 - lit) <= 2);
    const int corner_x = Frame::width() - 3, corner_y = Frame::height() - 3;
    CHECK(red(frame.at(corner_x, corner_y)) < red(world_only[size_t(corner_y) * Frame::width() + corner_x]));
    // The centered layout's opaque panel replaces the 3D pixels beneath it.
    const int panel_x = (Frame::width() - 40) / 2 + 2, panel_y = (Frame::height() - 24) / 2 + 2;
    CHECK(blue(frame.at(panel_x, panel_y)) == 31 && red(frame.at(panel_x, panel_y)) == 0);
    const int beside = red(world_only[size_t(panel_y) * Frame::width() + panel_x - 3]);
    CHECK(std::abs(red(frame.at(panel_x - 3, panel_y)) * 2 - beside) <= 2);

    CHECK(runtime.ui.update(runtime.world, frame.size(), menu_button()).consumed);
    CHECK(!runtime.menu().visible);
    frame.render(runtime.scene);
    runtime.ui.draw(runtime.world, frame.surface);
    CHECK(frame.pixels == world_only);
  }

  void modal_menu_takes_input_before_the_world_ui_beneath_it() {
    Runtime runtime;
    CHECK(runtime.load("menu.scene", "entity menu\n ScreenUi asset=assets/menu.ui.json visible=false modal=true\n"));
    Frame frame;
    frame.render(runtime.scene);
    const int x = Frame::width() / 2, y = Frame::height() / 2;
    sdk::Error3D error;

    // Hidden: the click is not consumed and reaches the world-space panel.
    auto pressed = runtime.ui.update(runtime.world, frame.size(), click(x, y, true));
    auto released = runtime.ui.update(runtime.world, frame.size(), click(x, y, false));
    CHECK(!pressed.consumed && !released.consumed && released.activated.empty());
    runtime.scene.pointer(float(x), float(y), true, error);
    CHECK(runtime.scene.pointer(float(x), float(y), false, error).id == "world");
    CHECK(error == sdk::Error3D::None);

    // Visible and modal: the same click activates the menu button and is consumed.
    runtime.menu().visible = true;
    pressed = runtime.ui.update(runtime.world, frame.size(), click(x, y, true));
    CHECK(pressed.consumed && pressed.blocks_world && pressed.activated.empty());
    released = runtime.ui.update(runtime.world, frame.size(), click(x, y, false));
    CHECK(released.consumed && released.activated == "go");
    CHECK(released.entity.index() == runtime.world.find("menu").index());

    // A modal layout also takes accept, and consumes input that hits nothing.
    CHECK(runtime.ui.update(runtime.world, frame.size(), accept()).activated == "go");
    const auto outside = runtime.ui.update(runtime.world, frame.size(), click(2, 2, true));
    CHECK(outside.consumed && outside.activated.empty());
    runtime.ui.update(runtime.world, frame.size(), click(2, 2, false));

    // A non-modal layout leaves the D-pad and accept to the game, and only claims clicks on its buttons.
    runtime.menu().modal = false;
    const auto ignored = runtime.ui.update(runtime.world, frame.size(), accept());
    CHECK(!ignored.consumed && !ignored.blocks_world && ignored.activated.empty());
    CHECK(!runtime.ui.update(runtime.world, frame.size(), click(2, 2, true)).consumed);
    runtime.ui.update(runtime.world, frame.size(), click(2, 2, false));
    CHECK(runtime.ui.update(runtime.world, frame.size(), click(x, y, true)).consumed);
    CHECK(runtime.ui.update(runtime.world, frame.size(), click(x, y, false)).activated == "go");

    // A non-interactive layout never takes input.
    runtime.menu().interactive = false;
    runtime.ui.update(runtime.world, frame.size(), click(x, y, true));
    CHECK(runtime.ui.update(runtime.world, frame.size(), click(x, y, false)).activated.empty());
  }

  void smaller_layers_draw_in_front_and_take_input() {
    Runtime runtime;
    CHECK(runtime.load("stack.scene", "entity menu\n ScreenUi asset=assets/menu.ui.json layer=5\n"
                                      "entity front\n ScreenUi asset=assets/front.ui.json layer=-1\n"));
    Frame frame;
    const int x = Frame::width() / 2, y = Frame::height() / 2;
    runtime.ui.update(runtime.world, frame.size(), click(x, y, true));
    CHECK(runtime.ui.update(runtime.world, frame.size(), click(x, y, false)).activated == "front");
    runtime.menu("front").layer = 9;
    runtime.ui.update(runtime.world, frame.size(), click(x, y, true));
    CHECK(runtime.ui.update(runtime.world, frame.size(), click(x, y, false)).activated == "go");
    runtime.menu("front").visible = false;
    runtime.menu("front").layer = -1;
    runtime.ui.update(runtime.world, frame.size(), click(x, y, true));
    CHECK(runtime.ui.update(runtime.world, frame.size(), click(x, y, false)).activated == "go");
  }

  void invalid_layouts_cancel_the_load_and_keep_the_active_menu() {
    Runtime runtime;
    CHECK(runtime.load("menu.scene", "entity menu\n ScreenUi asset=assets/menu.ui.json modal=true\n"));
    const auto menu = runtime.world.find("menu");

    CHECK(!runtime.load("missing.scene", "entity menu\n ScreenUi asset=assets/missing.ui.json\n"));
    CHECK(std::strstr(runtime.error.message, "missing.ui.json") && runtime.error.line > 0);
    CHECK(!runtime.load("suffix.scene", "entity menu\n ScreenUi asset=assets/quad.mesh.json\n"));
    CHECK(std::strstr(runtime.error.message, ".ui.json"));
    CHECK(!runtime.load("dim.scene", "entity menu\n ScreenUi asset=assets/menu.ui.json dim=256\n"));
    CHECK(std::strstr(runtime.error.message, "dim"));
    runtime.project.put("assets/broken.ui.json", "{\"width\":0}");
    CHECK(!runtime.load("broken.scene", "entity menu\n ScreenUi asset=assets/broken.ui.json\n"));
    CHECK(std::strstr(runtime.error.message, "broken.ui.json"));

    CHECK(runtime.world.alive(menu));
    Frame frame;
    CHECK(runtime.ui.blocks_world(runtime.world));
    CHECK(runtime.ui.update(runtime.world, frame.size(), accept()).activated == "go");
  }

  void prefab_layouts_are_ready_to_spawn() {
    Runtime runtime;
    CHECK(runtime.load("prefab.scene", "prefab popup\n ScreenUi asset=assets/menu.ui.json modal=true\n"));
    Frame frame;
    CHECK(!runtime.ui.blocks_world(runtime.world));
    const auto spawned = runtime.world.create();
    auto *component = runtime.screen_uis.emplace(spawned);
    CHECK(component);
    std::strcpy(component->asset, "assets/menu.ui.json");
    component->modal = true;
    CHECK(runtime.ui.blocks_world(runtime.world));
    CHECK(runtime.ui.update(runtime.world, frame.size(), accept()).activated == "go");
    std::strcpy(component->asset, "assets/front.ui.json"); // Not named by the scene: never drawn.
    CHECK(!runtime.ui.blocks_world(runtime.world));
  }

  void first_frame_after_load_does_not_allocate() {
    Runtime runtime;
    CHECK(runtime.load("menu.scene", "entity menu\n ScreenUi asset=assets/menu.ui.json modal=true\n"
                                     "entity front\n ScreenUi asset=assets/front.ui.json layer=-1\n"));
    Frame frame;
    const size_t before = allocations;
    const auto result = runtime.ui.update(runtime.world, frame.size(), accept());
    runtime.ui.draw(runtime.world, frame.surface);
    CHECK(allocations == before);
    CHECK(result.blocks_world);
  }

  void a_tap_within_one_frame_activates_the_button() {
    Runtime runtime;
    CHECK(runtime.load("menu.scene", "entity menu\n ScreenUi asset=assets/menu.ui.json modal=true\n"));
    Frame frame;
    auto tap = click(Frame::width() / 2, Frame::height() / 2, false);
    tap.pointer_pressed = true;
    const auto result = runtime.ui.update(runtime.world, frame.size(), tap);
    CHECK(result.activated == "go" && result.consumed);
  }
}

int main() {
  modal_menu_dims_and_draws_over_the_rendered_3d_frame();
  modal_menu_takes_input_before_the_world_ui_beneath_it();
  smaller_layers_draw_in_front_and_take_input();
  invalid_layouts_cancel_the_load_and_keep_the_active_menu();
  prefab_layouts_are_ready_to_spawn();
  first_frame_after_load_does_not_allocate();
  a_tap_within_one_frame_activates_the_button();
}
