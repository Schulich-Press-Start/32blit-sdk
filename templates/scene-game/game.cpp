#include "32blit.hpp"
#include "game_scene.hpp"
#include "scene.hpp"
#ifdef BLIT_SCENE_3D
#include "scene_3d_game.hpp"
#endif

sdk::GameScene game;
bool effects_failed = false;
#ifdef BLIT_SCENE_3D
std::unique_ptr<sdk::GameScene3D> game3d;
bool screen3d_ready = false;
#endif

// Open saved project data, honoring the editor's selected-scene launch override.
void init() {
#ifdef BLIT_SCENE_3D
  game3d = std::make_unique<sdk::GameScene3D>(game);
  screen3d_ready = sdk::set_screen_mode_3d();
#else
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
#endif
  const char *launch_path = blit::get_launch_path();
  std::string_view startup_scene;
  if(launch_path) startup_scene = launch_path;
  game.open(nullptr, startup_scene);
}

// GameScene::update runs Screen UI input, effects and 3D first. A visible modal
// ScreenUi pauses the world; MENU toggles layouts with menu_toggles.
void update(uint32_t time) {
  const sdk::GameSceneUpdate frame = game.update(time);
  effects_failed = frame.effects_error;
  if(!frame.activated.empty()) blit::log("ScreenUi: %.*s", int(frame.activated.size()), frame.activated.data());
  if(frame.paused || frame.effects_error || frame.consumed) return;
#ifdef BLIT_SCENE_3D
  const auto action = game3d->pointer(blit::pointer);
  if(!action.id.empty()) blit::log("Ui3D %u: %.*s", unsigned(action.document_index), int(action.id.size()), action.id.data());
#endif
}

// Actual 3D pass first, then the existing map/sprite 2D overlays, then screen UI.
void render(uint32_t time) {
  blit::screen.pen = blit::Pen(16, 25, 45);
  blit::screen.clear();
#ifdef BLIT_SCENE_3D
  if(!screen3d_ready) {
    blit::screen.pen = blit::Pen(255, 120, 100);
    blit::screen.text("3D requires an RGB565 framebuffer", blit::minimal_font, blit::Point(8, 8));
  } else game3d->render_or_report(blit::screen, blit::Point(8, 8));
#endif
  if(game.draw(time)) game.draw_ui();
  if(effects_failed) {
    blit::screen.pen = blit::Pen(255, 160, 100);
    blit::screen.text("Effect edit rejected", blit::minimal_font, blit::Point(8, 8));
    if(const sdk::SceneError *error = game.last_error()) blit::screen.text(error->message, blit::minimal_font, blit::Point(8, 20));
  }
}
