#include "game_scene.hpp"
#include "door_tracker.hpp"
#include "grid_navigation.hpp"
#include "grid_walker.hpp"
#include "ui_screen.hpp"
#include "audio_cues.hpp"
#include "progress_store.hpp"
#include "dialogue_box.hpp"
#include "vfx.hpp"

#include <cstdio>
#include <cmath>
#include "input_actions.hpp"

using namespace blit;

namespace {
  sdk::GameScene game;
  sdk::DoorTracker doors(game.world);
  sdk::GridNavigation navigation;
  sdk::GridWalker walker;
  sdk::UiScreen pause_menu;
  sdk::AudioCues menu_audio;
  sdk::DialogueBox guide_dialogue;
  sdk::Vfx fountain_pop;
  bool evening_coat = false;
  char clock_page[64] = "This device has no wall clock.";
  constexpr char day_sprite[] = "assets/gardener";
  constexpr char evening_sprite[] = "assets/sprite/gardener_evening";

  void apply_coat() {
    sdk::Sprite *sprite = game.world.get<sdk::Sprite>(game.world.find("player"));
    if (!sprite) return;
    if (evening_coat) sdk::set_text(sprite->asset, evening_sprite);
    else sdk::set_text(sprite->asset, day_sprite);
  }
  bool audio_ready = false;
  const char *progress_notice = nullptr;
  constexpr char progress_file[] = "garden-walk-progress.txt";
  struct Checkpoint { const char *id, *scene, *arrival; };
  constexpr Checkpoint checkpoints[]{
    {"garden", "scenes/main.scene", "from_shed"},
    {"shed", "scenes/shed.scene", "from_garden"},
    {"meadow", "scenes/connected/meadow.scene", "from_main"},
  };

  bool restore_checkpoint() {
    sdk::SaveRecord record("garden-walk", 1);
    switch (sdk::read_record(progress_file, record)) {
      case sdk::ProgressReadResult::missing:
        progress_notice = "NO CHECKPOINT SAVED";
        return false;
      case sdk::ProgressReadResult::error:
        progress_notice = "COULD NOT READ CHECKPOINT";
        return false;
      case sdk::ProgressReadResult::loaded: break;
    }
    for (const auto &checkpoint : checkpoints) {
      if (record.text("checkpoint") != checkpoint.id) continue;
      if (game.travel(checkpoint.scene, "player", checkpoint.arrival)) {
        progress_notice = "CHECKPOINT RESTORED";
        return true;
      }
      progress_notice = "CHECKPOINT DESTINATION UNAVAILABLE";
      return false;
    }
    progress_notice = "INVALID CHECKPOINT";
    return false;
  }

  void save_checkpoint() {
    for (const auto &checkpoint : checkpoints) {
      if (!game.position(checkpoint.arrival)) continue;
      sdk::SaveRecord record("garden-walk", 1);
      record.set("checkpoint", checkpoint.id);
      if (sdk::write_record(progress_file, record)) progress_notice = "CHECKPOINT SAVED";
      else progress_notice = "COULD NOT SAVE CHECKPOINT";
      return;
    }
    progress_notice = "NO CHECKPOINT IN THIS SCENE";
  }
  bool pause_available = false;
  bool paused = false;
  bool requested_route = false;
  bool ready = false;
  constexpr int width = 320;
  constexpr int height = 240;
  constexpr auto door_mask = sdk::collision_bit(1); // Door in blit-project.json.

  // Runs after every load: snap the player to its tile and take a fresh door baseline,
  // so arriving inside a door does not send the player straight back.
  void on_scene_loaded() {
    guide_dialogue.close();
    fountain_pop.stop();
    apply_coat();
    const Size cells = game.map_cells();
    navigation.resize(cells.w, cells.h);
    requested_route = false;
    walker.place(game, "player");
    doors.reset("player", door_mask);
  }

  // Search only on request. The tilemap tells us which cells are walkable.
  void find_fountain_route(const sdk::Transform2D &player) {
    const sdk::Transform2D *fountain = game.position("fountain");
    if (!fountain) return;
    game.find_route(navigation, game.cell_at(player), game.cell_at(*fountain));
    requested_route = true;
  }

  const sdk::Transform2D *nearby(const sdk::Transform2D &player, const char *name) {
    const sdk::Transform2D *target = game.position(name);
    const int range = game.tile_size();
    if (!target || std::abs(player.x - target->x) > range || std::abs(player.y - target->y) > range) return nullptr;
    return target;
  }

  void open_guide() {
    int64_t seconds;
    if (get_wall_clock(seconds)) {
      const int minutes = int((seconds % 86400 + 86400) % 86400) / 60;
      std::snprintf(clock_page, sizeof(clock_page), "The garden clock reads %02d:%02d UTC.", minutes / 60, minutes % 60);
    }
    evening_coat = !evening_coat;
    apply_coat();
    const char *coat_page = "Back to your green coat. Follow the path west to the garden.";
    if (evening_coat) coat_page = "Try this blue coat. Your trail continues west to the garden.";
    guide_dialogue.open({16, 180, 288, 40}, minimal_font, {
      "Welcome to the meadow! The ford is walkable, but the low hedge blocks your path.",
      clock_page,
      coat_page
    });
  }

  // The route is world-space debug art; the instruction bar remains screen-space.
  void draw_route(Point origin) {
    screen.pen = Pen(255, 218, 107);
    for (const Point cell : navigation.path())
      screen.circle(game.cell_center(cell) - origin, 2);
  }
}

// Named actions read their default button unless assets/input.bindings remaps them.
namespace {
  enum Action { Left, Right, Up, Down, Route, Pause, Accept, Back, ActionCount };
  struct NamedAction { const char *name; Button fallback; };
  constexpr NamedAction named_actions[ActionCount]{
    {"move_left", Button::DPAD_LEFT}, {"move_right", Button::DPAD_RIGHT}, {"move_up", Button::DPAD_UP},
    {"move_down", Button::DPAD_DOWN}, {"route", Button::A}, {"menu", Button::MENU},
    {"ui_accept", Button::A}, {"ui_back", Button::B}};
  sdk::InputActions input;
  sdk::InputActions::Handle actions[ActionCount];

  bool action_down(Action action) { return input.down(actions[action]); }
  bool action_pressed(Action action) { return input.pressed(actions[action]); }

  // One direction per step. Left/right wins a diagonal press, matching the menu.
  Direction requested_direction() {
    if (action_down(Left)) return Direction::left;
    if (action_down(Right)) return Direction::right;
    if (action_down(Up)) return Direction::up;
    if (action_down(Down)) return Direction::down;
    return Direction::none;
  }
}

// Open the authored garden and select the game's screen size.
void init() {
  set_screen_mode(ScreenMode::hires, Size(width, height));
  // A warp lands the player next to the return door, so a direction held through the
  // warp must be released before it can step back onto that door.
  walker.hold_until_released = true;
  ready = game.open(on_scene_loaded);
  if (ready) {
    pause_available = pause_menu.load("assets/pause.ui.json", game);
    audio_ready = menu_audio.load("assets/menu.audio.json", game);
    fountain_pop.load("assets/vfx/fountain-pop.vfx.json", game);
    for (const auto &checkpoint : checkpoints) game.preload_scene(checkpoint.scene);
  }
  for (int i = 0; i < ActionCount; ++i) actions[i] = input.action(named_actions[i].name, named_actions[i].fallback);
  if (ready) input.load(game.project_asset_path("assets/input.bindings"));
}

// Walk one tile at a time; a held direction keeps going, a blocked direction turns in place.
void update(uint32_t time) {
  input.update();
  const sdk::GameSceneUpdate frame = game.update(time);
  if (frame.paused || frame.effects_error) return;
  fountain_pop.update(time);
  if (guide_dialogue.active()) {
    if (action_pressed(Accept)) guide_dialogue.advance();
    else if (action_pressed(Back)) guide_dialogue.close();
    return;
  }
  if (pause_available && action_pressed(Pause)) {
    paused = !paused;
    progress_notice = nullptr;
    if (paused) pause_menu.reset_focus();
    return;
  }
  if (paused) {
    if (action_pressed(Back)) {
      paused = false;
      return;
    }
    const int dx = int(action_pressed(Right)) - int(action_pressed(Left));
    const int dy = int(action_pressed(Down)) - int(action_pressed(Up));
    const auto navigation = pause_menu.navigate(dx, dy, action_pressed(Accept));
    const auto command = navigation.activated;
    if (audio_ready) {
      if (!command.empty()) menu_audio.play("menu_confirm");
      else if (navigation.changed) menu_audio.play("menu_focus");
    }
    if (command == "resume") paused = false;
    else if (command == "show_route") {
      if (const auto *player = game.position("player")) find_fountain_route(*player);
      paused = false;
    } else if (command == "clear_route") {
      requested_route = false;
      paused = false;
    } else if (command == "save_checkpoint") {
      save_checkpoint();
    } else if (command == "restore_checkpoint") {
      if (restore_checkpoint()) paused = false;
    }
    return;
  }

  walker.update(game, "player", requested_direction());
  // A seam crossing reloads the world, so look the player up afterwards.
  sdk::Transform2D *player = game.position("player");
  if (!player) return;
  if (sdk::Sprite *sprite = game.world.get<sdk::Sprite>(game.world.find("player"))) {
    if (walker.state.facing == Direction::left) sprite->flip_x = true;
    if (walker.state.facing == Direction::right) sprite->flip_x = false;
  }
  if (walker.state.moving == Direction::none && (action_pressed(Accept) || action_pressed(Route))) {
    if (nearby(*player, "guide")) { open_guide(); return; }
    if (const auto *fountain = nearby(*player, "fountain"))
      fountain_pop.start(time, {int(fountain->x), int(fountain->y)});
  }
  if (action_pressed(Route)) find_fountain_route(*player);
  // Garden Walk chooses to travel on entry, after the SDK has finished querying.
  if (const sdk::Door *door = doors.entered()) game.travel(door->scene, "player", door->arrival);
}

// Scroll the whole scene, then draw a HUD in fixed screen coordinates.
void render(uint32_t time) {
  screen.pen = Pen(18, 30, 37);
  screen.clear();
  if (!ready) {
    game.draw(time); // Preserve the startup diagnostic on failed scene loads.
    return;
  }
  Point origin;
  if (!game.camera_origin("camera", origin) || !game.draw(time, origin)) return;
  if (requested_route) draw_route(origin);
  fountain_pop.draw(screen, origin);
  screen.pen = Pen(18, 30, 37);
  screen.rectangle(Rect(0, 0, width, 17));
  screen.pen = Pen(239, 242, 211);
  const char *hint = "GARDEN WALK / Z: ROUTE / ESC: PAUSE / EAST: MEADOW";
  if (const auto *player = game.position("player")) {
    if (nearby(*player, "guide")) hint = "Z / A: TALK TO THE MEADOW GUIDE";
    else if (nearby(*player, "fountain")) hint = "Z / A: PLAY THE FOUNTAIN EFFECT";
    else if (game.position("guide")) hint = "MEADOW / FOLLOW THE PATH TO THE GUIDE";
  }
  if (requested_route && navigation.path().empty()) hint = "NO ROUTE / MOVE AND TRY AGAIN";
  if (progress_notice) hint = progress_notice;
  screen.text(hint, minimal_font, Point(7, 5));
  if (paused) pause_menu.draw(screen);
  if (guide_dialogue.active()) {
    screen.pen = Pen(34, 51, 66);
    screen.rectangle({8, 172, 304, 60});
    guide_dialogue.draw(screen, Pen(239, 242, 211));
    screen.pen = Pen(255, 218, 107);
    screen.text("Z / A: NEXT", minimal_font, Point(16, 221));
  }
}
