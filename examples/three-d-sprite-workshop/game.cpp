#include "scene_3d_game.hpp"
#include "project_assets.hpp"
#include "scene.hpp"
#include "ui_screen.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <string>
#include <string_view>

using namespace blit;

namespace {
  sdk::GameScene game;
  sdk::GameScene3D *view = nullptr;
  // Reprojection: a render thread draws the world while every frame warps its newest image.
  sdk::Reprojection3D *reprojection = nullptr;
  sdk::UiScreen hud;
  std::array<sdk::Entity, 3> actors{};
  sdk::Entity panel{};
  int width = 0, height = 0;
  bool ready = false, hud_ready = false, waving = false, flipped = false;
  bool reset_failed = false;
  uint32_t facing = 1;
  // The camera walk: HOME starts and stops a slow side-to-side dolly, so the warp has work to do.
  bool walking = false;
  uint32_t walk_ms = 0;
  const float walk_period_ms = 6000;
  const float walk_distance = 1.5f;
  const float two_pi = 6.2831853f;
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

  bool same_entity(sdk::Entity a, sdk::Entity b) {
    return a.index() == b.index() && a.generation() == b.generation();
  }

  // The animated sprites are overlays, redrawn at their current pose over the warped image.
  // camera_lantern is alpha-blended and still, so it stays in the rendered frame.
  bool is_animated_sprite(const void *, sdk::Entity entity) noexcept {
    return same_entity(entity, actors[0]) || same_entity(entity, actors[1]);
  }

  void next_reprojection_mode() {
    const auto mode = reprojection->mode();
    if(mode == sdk::ReprojectionMode3D::Off) reprojection->set_mode(sdk::ReprojectionMode3D::Adaptive);
    else if(mode == sdk::ReprojectionMode3D::Adaptive) reprojection->set_mode(sdk::ReprojectionMode3D::Always);
    else reprojection->set_mode(sdk::ReprojectionMode3D::Off);
    last_action = mode == sdk::ReprojectionMode3D::Off ? "REPROJECTION: ADAPTIVE"
                : mode == sdk::ReprojectionMode3D::Adaptive ? "REPROJECTION: ALWAYS" : "REPROJECTION: OFF";
  }

  // The scene camera at the render time, moved sideways while the camera walks.
  bool screen_camera(uint32_t time, sdk::Camera3DValue &camera) {
    const sdk::Entity entity = game.world.find("camera");
    const auto *lens = game.world.get<sdk::Camera3D>(entity);
    sdk::Transform3D pose;
    if(!lens || !game.sample_render_transform(entity, time, pose)) return false;
    if(sdk::to_camera3d_value(pose, *lens, camera)) return false;
    const float sway = walk_distance * std::sin(two_pi * float(walk_ms) / walk_period_ms);
    camera.position.x += sway;
    camera.target.x += sway;
    return true;
  }

  void draw_world(uint32_t time) {
    sdk::Camera3DValue camera;
    sdk::Error3D error = sdk::Error3D::None;
    if(!screen_camera(time, camera) ||
       !reprojection->render(screen, camera, {nullptr, is_animated_sprite}, error)) {
      view->render_or_report(screen);
    }
  }

  void draw_reprojection_status() {
    char text[48];
    std::snprintf(text, sizeof(text), "%s %.0f/S", sdk::reprojection_mode_name(reprojection->mode()),
                  double(reprojection->render_rate()));
    screen.pen = Pen(171, 232, 221);
    screen.text(text, minimal_font, Point(width - 4, 4), true, TextAlign::top_right);
  }
}

void init() {
  width = sdk::Renderer3D::render_width();
  height = sdk::Renderer3D::render_height();
  if(!sdk::set_screen_mode_3d()) return;
  static sdk::GameScene3D scene(game);
  view = &scene;
  // Created after the scene so it is destroyed first; it starts Off. JOYSTICK cycles the mode.
  static sdk::Reprojection3D frames(scene.scene());
  reprojection = &frames;
  scene.attach(&frames);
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
  if(button_just_pressed(Button::JOYSTICK)) next_reprojection_mode();
  if(button_just_pressed(Button::HOME)) {
    walking = !walking;
    last_action = walking ? "CAMERA WALK: ON" : "CAMERA WALK: OFF";
  }
  if(walking) walk_ms = (walk_ms + blit::update_interval_ms) % uint32_t(walk_period_ms);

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
  draw_world(time);

  // Screen-space UI is intentionally drawn after all depth-tested world content.
  hud.draw(screen);
  screen.pen = reset_failed ? Pen(255, 178, 127) : Pen(171, 232, 221);
  screen.text(reset_failed ? "RELOAD FAILED / ACTIVE SCENE KEPT" : last_action,
              minimal_font, Point(7, height - 11));
  draw_reprojection_status();
  game.draw_ui();
}
