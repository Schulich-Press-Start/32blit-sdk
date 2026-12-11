#include "32blit.hpp"
#include "game_scene.hpp"
#include "scene.hpp"

// The four effects of the official 32blit particle example, rebuilt as editable .vfx.json assets.
// Everything you see is scene content in scenes/main.scene: ParticleEmitter2D entities for the effects,
// Sprite entities for the floors and a ScreenUi for the labels. This file only adds the two buttons.

using namespace blit;

namespace {
  sdk::GameScene game;
  bool effects_failed = false;

  constexpr int effect_count = 4;
  constexpr const char *effect_entities[effect_count] = {"smoke", "sparks", "bouncing_rain", "basic_rain"};

  // -1 shows every effect; otherwise only that effect keeps emitting.
  int solo = -1;

  sdk::ParticleEmitter2D *effect(int index) {
    return game.world.get<sdk::ParticleEmitter2D>(game.world.find(effect_entities[index]));
  }

  // A: changing an emitter's seed restarts it with a fresh, still repeatable, set of particles.
  void restart_effects() {
    for (int i = 0; i < effect_count; i++) {
      sdk::ParticleEmitter2D *emitter = effect(i);
      if (emitter) emitter->seed++;
    }
  }

  // B: show one effect at a time, then all of them again. Stopped emitters let their particles finish.
  void show_next_effect() {
    solo++;
    if (solo == effect_count) solo = -1;
    for (int i = 0; i < effect_count; i++) {
      sdk::ParticleEmitter2D *emitter = effect(i);
      if (emitter) emitter->emitting = solo < 0 || solo == i;
    }
  }
}

void init() {
  set_screen_mode(ScreenMode::hires, Size(320, 240));
  const char *launch_path = get_launch_path();
  std::string_view startup_scene;
  if (launch_path) startup_scene = launch_path;
  game.open(nullptr, startup_scene);
}

void update(uint32_t time) {
  const sdk::GameSceneUpdate frame = game.update(time);
  effects_failed = frame.effects_error;
  if (frame.paused || frame.consumed) return;

  if (buttons.released & Button::A) restart_effects();
  if (buttons.released & Button::B) show_next_effect();
}

void render(uint32_t time) {
  screen.pen = Pen(0, 0, 0);
  screen.clear();
  if (game.draw(time)) game.draw_ui();
  if (effects_failed) {
    screen.pen = Pen(255, 160, 100);
    if (const sdk::SceneError *error = game.last_error()) screen.text(error->message, minimal_font, Point(5, 40));
  }
}
