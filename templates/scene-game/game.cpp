#include "32blit.hpp"
#include "game_scene.hpp"
#include "scene.hpp"
#include <cstdio>
#ifdef BLIT_SCENE_3D
#include "scene_3d_game.hpp"
#endif

sdk::GameScene game;
bool effects_failed = false;
#ifdef BLIT_SCENE_3D
std::unique_ptr<sdk::GameScene3D> game3d;
bool screen3d_ready = false;
sdk::Error3D reported_pointer_error=sdk::Error3D::None;
#endif

// Open saved project data, honoring the editor's selected-scene launch override.
void init() {
#ifdef BLIT_SCENE_3D
  game3d = std::make_unique<sdk::GameScene3D>(game);
  screen3d_ready = blit::set_screen_mode(blit::ScreenMode::hires, blit::PixelFormat::RGB565,
    blit::Size(sdk::Renderer3D::render_width(), sdk::Renderer3D::render_height()));
#else
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
#endif
  const auto *launch_path = blit::get_launch_path();
  game.open(nullptr, launch_path ? std::string_view(launch_path) : std::string_view{});
}

// Screen UI takes input first. A visible modal ScreenUi pauses the world; MENU
// toggles layouts with menu_toggles. Motion, animation and physics consume
// simulation time; Pause redraws advance none.
void update(uint32_t time) {
  const auto ui = game.update_ui();
  if(!ui.activated.empty()) std::printf("ScreenUi: %.*s\n", int(ui.activated.size()), ui.activated.data());
  if(ui.blocks_world) {
    game.reset_effects_clock(time);
#ifdef BLIT_SCENE_3D
    game3d->reset_clock(blit::now());
#endif
    return;
  }
  if(!game.update_effects(time)) {
    if(!effects_failed) if(const auto *error = game.last_error())
      std::fprintf(stderr, "Scene effects: %s: %s\n", error->file, error->message);
    effects_failed = true;
    game.reset_effects_clock(time);
    return;
  }
  effects_failed = false;
#ifdef BLIT_SCENE_3D
  game3d->update(time);
  if(ui.consumed) return;
  sdk::Error3D error;
  const auto action=game3d->pointer(blit::pointer,error);
  if(error!=reported_pointer_error) {
    if(error!=sdk::Error3D::None) std::fprintf(stderr,"Viewport pointer: %s\n",sdk::error_text(error));
    reported_pointer_error=error;
  }
  if(!action.id.empty()) std::printf("Ui3D %u: %.*s\n",unsigned(action.document_index),int(action.id.size()),action.id.data());
#else
  (void)time;
#endif
}

// Actual 3D pass first, then the existing map/sprite 2D overlays, then screen UI.
void render(uint32_t time) {
  blit::screen.pen = blit::Pen(16, 25, 45);
  blit::screen.clear();
#ifdef BLIT_SCENE_3D
  sdk::Error3D error;
  if(!screen3d_ready) {
    blit::screen.pen = blit::Pen(255, 120, 100);
    blit::screen.text("3D requires an RGB565 framebuffer", blit::minimal_font, blit::Point(8, 8));
  } else if(!game3d->render(blit::screen, error)) {
    blit::screen.pen = blit::Pen(255, 120, 100);
    blit::screen.text(sdk::error_text(error), blit::minimal_font, blit::Point(8, 8));
    blit::screen.text(game3d->scene().last_error().message, blit::minimal_font, blit::Point(8, 20));
  }
#endif
  if(game.draw(time)) game.draw_ui();
  if(effects_failed) {
    blit::screen.pen = blit::Pen(255, 160, 100);
    blit::screen.text("Effect edit rejected", blit::minimal_font, blit::Point(8, 8));
    if(const auto *error = game.last_error()) blit::screen.text(error->message, blit::minimal_font, blit::Point(8, 20));
  }
}
