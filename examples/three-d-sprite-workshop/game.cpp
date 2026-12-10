#include "scene_3d_game.hpp"
#include "project_assets.hpp"
#include "scene.hpp"
#include "ui_screen.hpp"

#include <array>
#include <cstdio>
#include <exception>
#include <string>
#include <string_view>

using namespace blit;

namespace {
  sdk::GameScene game;
  sdk::GameScene3D *view = nullptr;
  sdk::UiScreen hud;
  std::array<sdk::Entity, 3> actors{};
  sdk::Entity panel{};
  int width = 0, height = 0;
  bool ready = false, hud_ready = false, waving = false, flipped = false;
  bool reset_failed = false;
  uint32_t facing = 1;
  const char *last_action = "CLICK PANEL OR USE D-PAD / X";
  std::string hud_error;
  sdk::Error3D reported_render_error = sdk::Error3D::None;
  sdk::Error3D reported_pointer_error = sdk::Error3D::None;

  enum class Action { None, Clip, Flip, Facing, Reset, Resume };

  Action action_from_id(std::string_view id) noexcept {
    if(id == "clip") return Action::Clip;
    if(id == "flip") return Action::Flip;
    if(id == "facing") return Action::Facing;
    if(id == "reset") return Action::Reset;
    if(id == "resume") return Action::Resume;
    return Action::None;
  }

  void report_load_error() {
    if(const auto *error = game.last_error())
      std::fprintf(stderr, "Sprite Workshop: %s:%u: %s\n", error->file,
                   unsigned(error->line), error->message);
  }

  // A committed reload replaces entity generations and resets the simulation.
  void bind_scene() {
    actors = {game.world.find("courier"), game.world.find("fixed_lantern"),
              game.world.find("camera_lantern")};
    panel = game.world.find("workbench_controls");
    waving = false;
    flipped = false;
    facing = 1;
    reset_failed = false;
    last_action = "CLICK PANEL OR USE D-PAD / X";
    reported_render_error = sdk::Error3D::None;
    reported_pointer_error = sdk::Error3D::None;
    hud_error.clear();
    hud_ready = false;
    try {
      const auto assets = game.project_assets();
      auto layout = *assets->json("assets/ui/hud.ui.json");
      // Adapt the authored HUD once, never scale or guess the compiled framebuffer.
      layout["width"] = width;
      layout["height"] = height;
      for(auto &widget : layout["widgets"]) {
        const auto &id = widget["id"].get_ref<const std::string &>();
        if(id == "top" || id == "bottom") widget["w"] = width;
        if(id == "bottom") widget["y"] = height - 27;
        if(id == "controls") widget["y"] = height - 23;
      }
      hud_ready = hud.load(layout, assets->root(), &hud_error);
    } catch(const std::exception &error) {
      hud_error = error.what();
    }
    if(!hud_ready)
      std::fprintf(stderr, "Sprite Workshop HUD: %s\n", hud_error.c_str());
  }

  void apply(Action action) {
    switch(action) {
      case Action::Clip:
        waving = !waving;
        for(const auto actor : actors)
          if(auto *sprite = game.world.get<sdk::Sprite3D>(actor))
            std::snprintf(sprite->clip, sizeof(sprite->clip), "%s", waving ? "wave" : "idle");
        last_action = waving ? "CLIP: WAVE" : "CLIP: IDLE";
        break;
      case Action::Flip:
        flipped = !flipped;
        for(const auto actor : actors)
          if(auto *sprite = game.world.get<sdk::Sprite3D>(actor)) sprite->flip_x = flipped;
        last_action = flipped ? "FLIP: ON" : "FLIP: OFF";
        break;
      case Action::Facing:
        facing = (facing + 1) % 3;
        if(auto *sprite = game.world.get<sdk::Sprite3D>(actors[0])) sprite->billboard = sdk::BillboardMode3D(facing);
        last_action = facing == 0 ? "COURIER: FIXED" : facing == 1 ? "COURIER: AXIAL Y" : "COURIER: CAMERA";
        break;
      case Action::Reset:
        // Decode the activation ID before reload invalidates panel-owned views.
        if(game.open(bind_scene)) ready = hud_ready;
        else {
          reset_failed = true;
          report_load_error();
        }
        break;
      case Action::Resume:
        if(auto *menu = game.world.get<sdk::ScreenUi>(game.world.find("pause_menu"))) menu->visible = false;
        last_action = "RESUMED";
        break;
      case Action::None:
        break;
    }
  }
}

void init() {
  width = sdk::Renderer3D::render_width();
  height = sdk::Renderer3D::render_height();
  if(!set_screen_mode(ScreenMode::hires, PixelFormat::RGB565, Size(width, height))) {
    std::fprintf(stderr, "Sprite Workshop: RGB565 screen setup failed\n");
    return;
  }
  static sdk::GameScene3D scene(game);
  view = &scene;
  ready = game.open(bind_scene) && hud_ready;
  if(!ready) report_load_error();
}

void update(uint32_t time) {
  if(!view) return;
  if(!ready) {
    if(sdk::button_pressed(Button::MENU)) apply(Action::Reset);
    return;
  }

  // The pause menu takes input first; while it is open the world neither moves nor reacts.
  const auto ui = game.update_ui();
  if(!ui.activated.empty()) {
    apply(action_from_id(ui.activated));
    return;
  }
  if(ui.blocks_world) {
    view->reset_clock(blit::now());
    return;
  }
  if(ui.consumed) return;

  // Scene3D is the only animation/motion clock; Render never advances it.
  view->update(time);
  if(sdk::button_pressed(Button::A)) apply(Action::Clip);
  if(sdk::button_pressed(Button::B)) apply(Action::Flip);
  if(sdk::button_pressed(Button::Y)) apply(Action::Facing);

  sdk::Error3D error = sdk::Error3D::None;
  const auto pointer_action = view->pointer(blit::pointer, error);
  if(error != reported_pointer_error) {
    if(error != sdk::Error3D::None)
      std::fprintf(stderr, "Sprite Workshop pointer: %s\n", sdk::error_text(error));
    reported_pointer_error = error;
  }
  const auto pointer_command = action_from_id(pointer_action.id);
  if(pointer_command != Action::None) {
    apply(pointer_command);
    return;
  }

  const int dx = int(sdk::button_pressed(Button::DPAD_RIGHT)) - int(sdk::button_pressed(Button::DPAD_LEFT));
  const int dy = int(sdk::button_pressed(Button::DPAD_DOWN)) - int(sdk::button_pressed(Button::DPAD_UP));
  const bool accept = sdk::button_pressed(Button::X);
  if(dx || dy || accept) {
    const auto action = view->scene().navigate_ui(panel, dx, dy, accept, error);
    if(error == sdk::Error3D::None) apply(action_from_id(action.id));
    else std::fprintf(stderr, "Sprite Workshop navigation: %s\n", sdk::error_text(error));
  }
}

void render(uint32_t time) {
  screen.pen = Pen(18, 27, 41);
  screen.clear();
  if(!ready) {
    if(!hud_error.empty()) {
      screen.pen = Pen(255, 178, 127);
      screen.text(hud_error, minimal_font, Rect(8, 30, width - 16, height - 40), true);
    } else game.draw(time);
    return;
  }
  sdk::Error3D error = sdk::Error3D::None;
  if(!view->render(screen, error)) {
    if(error != reported_render_error)
      std::fprintf(stderr, "Sprite Workshop render: %s\n", sdk::error_text(error));
    reported_render_error = error;
    screen.pen = Pen(255, 178, 127);
    screen.text(sdk::error_text(error), minimal_font, Point(8, 40));
  } else reported_render_error = sdk::Error3D::None;

  // Screen-space UI is intentionally drawn after all depth-tested world content.
  hud.draw(screen);
  screen.pen = reset_failed ? Pen(255, 178, 127) : Pen(171, 232, 221);
  screen.text(reset_failed ? "RELOAD FAILED / ACTIVE SCENE KEPT" : last_action,
              minimal_font, Point(7, height - 11));
  game.draw_ui();
}
