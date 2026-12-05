#include "scene_3d_game.hpp"
#include "physics_3d_components.hpp"
#include "scene.hpp"

#include <cstdio>

using namespace blit;

namespace {
  int width=0, height=0;
  sdk::GameScene game;
  sdk::GameScene3D *view = nullptr;
  sdk::Entity ball;
  bool ready = false;
  bool reset_failed = false;
  sdk::Error3D reported_render_error = sdk::Error3D::None;

  // Reload replaces entity generations. Bind again only after a committed load.
  void bind_scene() {
    ball = game.world.find("jump_ball");
    reset_failed = false;
    reported_render_error = sdk::Error3D::None;
  }

  void report_load_error() {
    if (const auto *error = game.last_error())
      std::fprintf(stderr, "Physics Workshop: %s:%u: %s\n",
                   error->file, unsigned(error->line), error->message);
  }
}

void init() {
  width=sdk::Renderer3D::render_width();height=sdk::Renderer3D::render_height();
  if(!set_screen_mode(ScreenMode::hires,PixelFormat::RGB565,Size(width,height))) {
    std::fprintf(stderr,"Physics Workshop: RGB565 screen setup failed\n");return;
  }
  static sdk::GameScene3D scene(game);
  view = &scene;
  ready = game.open(bind_scene);
  if (!ready) report_load_error();
}

void update(uint32_t time) {
  if (sdk::button_pressed(Button::MENU) || sdk::button_pressed(Button::B)) {
    // A failed reload deliberately preserves the last playable scene and handles.
    if (game.open(bind_scene)) ready = true;
    else {
      reset_failed = true;
      report_load_error();
    }
    return;
  }
  if (!ready) return;
  if (sdk::button_pressed(Button::A)) {
    if (auto *velocity = game.world.get<sdk::Velocity3D>(ball))
      velocity->y += 6.5f;
  }
  // GameScene3D owns the same pause-aware 10-ms simulation clock as editor Play.
  // Render consumes the published pose; it never advances bodies or ropes.
  view->update(time);
}

void render(uint32_t time) {
  screen.pen = Pen(17, 23, 34);
  screen.clear();
  if (!ready) {
    game.draw(time);
    return;
  }
  sdk::Error3D error = sdk::Error3D::None;
  if (!view->render(screen, error)) {
    if (error != reported_render_error) {
      std::fprintf(stderr, "Physics Workshop render: %s\n", sdk::error_text(error));
      reported_render_error = error;
    }
    screen.pen = Pen(255, 178, 127);
    screen.text(sdk::error_text(error), minimal_font, Point(8, 116));
  } else {
    reported_render_error = sdk::Error3D::None;
  }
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
