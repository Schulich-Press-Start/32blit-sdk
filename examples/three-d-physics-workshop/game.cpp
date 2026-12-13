#include "scene_3d_game.hpp"
#include "physics_3d_components.hpp"
#include "scene.hpp"

using namespace blit;

namespace {
  int width=0, height=0;
  sdk::GameScene game;
  sdk::GameScene3D *view = nullptr;
  sdk::Entity ball;
  bool ready = false;
  bool reset_failed = false;

  // Reload replaces entity generations. Bind again only after a committed load.
  void bind_scene() {
    ball = game.world.find("jump_ball");
    reset_failed = false;
  }
}

void init() {
  width = sdk::Renderer3D::screen_width();
  height = sdk::Renderer3D::screen_height();
  if (!sdk::set_screen_mode_3d()) return;
  static sdk::GameScene3D scene(game);
  view = &scene;
  ready = game.open(bind_scene);
}

void update(uint32_t time) {
  if (button_just_pressed(Button::MENU) || button_just_pressed(Button::B)) {
    // A failed reload deliberately preserves the last playable scene and handles.
    if (game.open(bind_scene)) ready = true;
    else reset_failed = true;
    return;
  }
  if (!ready) return;
  if (button_just_pressed(Button::A)) {
    if (auto *velocity = game.world.get<sdk::Velocity3D>(ball))
      velocity->y += 6.5f;
  }
  // GameScene3D owns the same pause-aware 10-ms simulation clock as editor Play.
  // Render consumes the published pose; it never advances bodies or ropes.
  game.update(time);
}

void render(uint32_t time) {
  screen.pen = Pen(17, 23, 34);
  screen.clear();
  if (!ready) {
    game.draw(time);
    return;
  }
  view->render_or_report(screen, Point(8, 116));
  screen.pen = Pen(17, 23, 34);
  screen.rectangle(Rect(0, 0, width, 25));
  screen.rectangle(Rect(0, height - 16, width, 16));
  screen.pen = Pen(233, 240, 249);
  screen.text("PIP3D / PHYSICS WORKSHOP", minimal_font, Point(7, 4));
  screen.text("A: BALL HOP   B / MENU: RESET", minimal_font, Point(7, 14));
  screen.pen = reset_failed ? Pen(255, 178, 127) : Pen(164, 214, 226);
  screen.text(reset_failed ? "RELOAD FAILED / ACTIVE SCENE KEPT" :
              "5 SHAPES / 2 JOINTS / FIXED-END ROPE", minimal_font,
              Point(7, height - 11));
}
