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

  enum class Action { None, Clip, Flip, Facing, Reset, Resume };

  Action action_from_id(std::string_view id) noexcept {
    if(id == "clip") return Action::Clip;
    if(id == "flip") return Action::Flip;
    if(id == "facing") return Action::Facing;
    if(id == "reset") return Action::Reset;
    if(id == "resume") return Action::Resume;
    return Action::None;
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
      hud_ready = hud.load(layout, assets->root());
      hud_error = hud.last_error();
    } catch(const std::exception &error) {
      hud_error = error.what();
    }
    if(!hud_ready) blit::log(blit::LogLevel::Error, "Sprite Workshop HUD: %s", hud_error.c_str());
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
        else reset_failed = true;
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
  if(!sdk::set_screen_mode_3d()) return;
  static sdk::GameScene3D scene(game);
  view = &scene;
  ready = game.open(bind_scene) && hud_ready;
}

void update(uint32_t time) {
  if(!view) return;
  if(!ready) {
    if(button_just_pressed(Button::MENU)) apply(Action::Reset);
    return;
  }

  // The pause menu takes input first; while it is open the world neither moves nor reacts.
  // GameScene3D is the only animation/motion clock and advances here; Render never advances it.
  const sdk::GameSceneUpdate frame = game.update(time);
  if(!frame.activated.empty()) {
    apply(action_from_id(frame.activated));
    return;
  }
  if(frame.paused || frame.consumed) return;

  if(button_just_pressed(Button::A)) apply(Action::Clip);
  if(button_just_pressed(Button::B)) apply(Action::Flip);
  if(button_just_pressed(Button::Y)) apply(Action::Facing);

  const auto pointer_command = action_from_id(view->pointer(blit::pointer).id);
  if(pointer_command != Action::None) {
    apply(pointer_command);
    return;
  }

  const Point move = pressed_dpad();
  const bool accept = button_just_pressed(Button::X);
  if(move.x || move.y || accept) {
    sdk::Error3D error = sdk::Error3D::None;
    const auto action = view->scene().navigate_ui(panel, move.x, move.y, accept, error);
    if(error == sdk::Error3D::None) apply(action_from_id(action.id));
    else blit::log(blit::LogLevel::Error, "Sprite Workshop navigation: %s", sdk::error_text(error));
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
  view->render_or_report(screen);

  // Screen-space UI is intentionally drawn after all depth-tested world content.
  hud.draw(screen);
  screen.pen = reset_failed ? Pen(255, 178, 127) : Pen(171, 232, 221);
  screen.text(reset_failed ? "RELOAD FAILED / ACTIVE SCENE KEPT" : last_action,
              minimal_font, Point(7, height - 11));
  game.draw_ui();
}
