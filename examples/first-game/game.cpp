#include "game_scene.hpp"
#include "input_actions.hpp"
#include "overlap_tracker.hpp"
#include "scene.hpp"
#include "audio_cues.hpp"
#include "progress_store.hpp"
#include "vfx.hpp"

#include <cstdio>

// The scene from the editor, with its map and entities.
sdk::GameScene game;
bool ready = false;

// The named actions from assets/input.bindings.
sdk::InputActions input;
sdk::InputActions::Handle move_left;
sdk::InputActions::Handle move_right;
sdk::InputActions::Handle move_up;
sdk::InputActions::Handle move_down;

// How fast the player walks, and how long one update lasts.
const float player_speed = 90.0f;
const float seconds_per_update = blit::update_interval_ms / 1000.0f;

// The category numbers from collision_categories in blit-project.json.
const uint32_t enemy_category = 1;
const uint32_t coin_category = 2;

// One slime in the arena and how fast it slides, in pixels per second.
struct Slime {
  sdk::Entity entity;
  blit::Vec2 velocity;
};

// The slimes alive now: the first slime_count entries of the array.
const int max_slimes = 40;
Slime slimes[max_slimes];
int slime_count = 0;

// Reports the boxes the player starts or stops touching.
sdk::OverlapTracker touches(game.world);

// The coin in the arena, the score and whether a round is running.
sdk::Entity coin;
int score = 0;
bool playing = false;

// The time update() received last, and when the next slime appears, in milliseconds.
uint32_t game_time = 0;
uint32_t next_slime_time = 0;
const uint32_t slime_interval_ms = 600;

// True after a round has ended, to show GAME OVER.
bool round_over = false;

// The sound effects from assets/audio/cues.audio.json.
sdk::AudioCues sounds;
bool sounds_ready = false;

// The coin sparkle from assets/vfx/sparkle.vfx.json.
sdk::Vfx sparkle;
bool sparkle_ready = false;

// The best score, and the file that keeps it between runs.
sdk::SaveRecord save_record("slime-dodge", 1);
const char save_file[] = "slime-dodge.sav";
int best_score = 0;

// Register the four movement actions and read their keys from assets/input.bindings.
void register_actions() {
  move_left = input.action("move_left");
  move_right = input.action("move_right");
  move_up = input.action("move_up");
  move_down = input.action("move_down");
  input.load(game.project_asset_path("assets/input.bindings"));
}

// Turn the held movement actions into a direction of length 0 or 1.
blit::Vec2 read_direction() {
  blit::Vec2 direction(0.0f, 0.0f);
  if(input.down(move_left)) {
    direction.x = direction.x - 1.0f;
  }
  if(input.down(move_right)) {
    direction.x = direction.x + 1.0f;
  }
  if(input.down(move_up)) {
    direction.y = direction.y - 1.0f;
  }
  if(input.down(move_down)) {
    direction.y = direction.y + 1.0f;
  }
  if(direction.length() > 0.0f) {
    direction.normalize();
  }
  return direction;
}

// Play the walk clip while moving and the idle clip while standing, and face the way we walk.
void animate_player(blit::Vec2 direction) {
  sdk::Sprite *sprite = game.world.get<sdk::Sprite>(game.world.find("player"));
  if(sprite == nullptr) {
    return;
  }
  if(direction.length() > 0.0f) {
    sdk::set_text(sprite->clip, "walk");
  } else {
    sdk::set_text(sprite->clip, "idle");
  }
  if(direction.x < 0.0f) {
    sprite->flip_x = true;
  }
  if(direction.x > 0.0f) {
    sprite->flip_x = false;
  }
}

// Move the player with the input actions. Solid tiles stop it.
void move_player() {
  sdk::Transform2D *position = game.position("player");
  const sdk::BoxCollider2D *shape = game.collider("player");
  if(position == nullptr || shape == nullptr) {
    return;
  }
  blit::Vec2 direction = read_direction();
  blit::Vec2 step = direction * (player_speed * seconds_per_update);
  game.move_against_tiles(*position, *shape, step);
  animate_player(direction);
}

// Destroy slime number index and move the last slime into its place.
void remove_slime(int index) {
  game.world.destroy(slimes[index].entity);
  slime_count = slime_count - 1;
  slimes[index] = slimes[slime_count];
}

// True when a position is more than one tile outside the arena.
bool is_outside_arena(const sdk::Transform2D &position) {
  blit::Size size = game.map_size();
  float margin = 16.0f;
  if(position.x < -margin || position.y < -margin) {
    return true;
  }
  if(position.x > size.w + margin || position.y > size.h + margin) {
    return true;
  }
  return false;
}

// Slide every slime along its velocity and remove the ones that have left the arena.
void move_slimes() {
  for(int i = slime_count - 1; i >= 0; i--) {
    sdk::Transform2D *position = game.world.get<sdk::Transform2D>(slimes[i].entity);
    position->x = position->x + slimes[i].velocity.x * seconds_per_update;
    position->y = position->y + slimes[i].velocity.y * seconds_per_update;
    if(is_outside_arena(*position)) {
      remove_slime(i);
    }
  }
}

// Destroy every slime.
void remove_all_slimes() {
  for(int i = slime_count - 1; i >= 0; i--) {
    remove_slime(i);
  }
}

// A random number between low and high.
float random_between(float low, float high) {
  float fraction = (blit::random() % 10001) / 10000.0f;
  return low + (high - low) * fraction;
}

// A random point just outside one of the four edges of the arena.
blit::Vec2 random_edge_point() {
  blit::Size size = game.map_size();
  float width = static_cast<float>(size.w);
  float height = static_cast<float>(size.h);
  int edge = blit::random() % 4;
  if(edge == 0) {
    return blit::Vec2(random_between(0.0f, width), -8.0f);
  }
  if(edge == 1) {
    return blit::Vec2(random_between(0.0f, width), height + 8.0f);
  }
  if(edge == 2) {
    return blit::Vec2(-8.0f, random_between(0.0f, height));
  }
  return blit::Vec2(width + 8.0f, random_between(0.0f, height));
}

// Create a slime from the slime prefab at an edge and send it across the arena.
void spawn_slime() {
  if(slime_count == max_slimes) {
    return;
  }
  blit::Vec2 start = random_edge_point();
  sdk::SceneError error;
  sdk::Entity entity = game.scene_runtime()->spawn("slime", start.x, start.y, error);
  if(!entity) {
    blit::log("%s", error.message);
    return;
  }
  blit::Size size = game.map_size();
  blit::Vec2 target(random_between(64.0f, size.w - 64.0f), random_between(48.0f, size.h - 48.0f));
  blit::Vec2 direction = target - start;
  direction.normalize();
  slimes[slime_count].entity = entity;
  slimes[slime_count].velocity = direction * random_between(40.0f, 90.0f);
  slime_count = slime_count + 1;
  sdk::Sprite *sprite = game.world.get<sdk::Sprite>(entity);
  if(direction.x < 0.0f) {
    sprite->flip_x = true;
  }
}

// Create a slime every slime_interval_ms milliseconds of game time.
void spawn_slimes_over_time() {
  if(game_time >= next_slime_time) {
    spawn_slime();
    next_slime_time = game_time + slime_interval_ms;
  }
}

// Put the coin on a random tile inside the walls.
void spawn_coin() {
  blit::Size cells = game.map_cells();
  int column = 2 + blit::random() % (cells.w - 4);
  int row = 2 + blit::random() % (cells.h - 4);
  blit::Point centre = game.cell_center(blit::Point(column, row));
  float x = static_cast<float>(centre.x);
  float y = static_cast<float>(centre.y);
  sdk::SceneError error;
  coin = game.scene_runtime()->spawn("coin", x, y, error);
}

// Show or hide the menu layout of the menu entity.
void show_menu(bool visible) {
  sdk::ScreenUi *menu = game.world.get<sdk::ScreenUi>(game.world.find("menu"));
  menu->visible = visible;
}

// Play a cue from the audio cue file, if the file loaded.
void play_sound(const char *cue) {
  if(sounds_ready) {
    sounds.play(cue);
  }
}

// Start the sparkle at a point on the map, if the effect loaded.
void show_sparkle(blit::Point where) {
  if(sparkle_ready) {
    sparkle.start(game_time, where, blit::random());
  }
}

// Read the best score from the save file, if there is one.
void load_best_score() {
  if(sdk::read_record(save_file, save_record) == sdk::ProgressReadResult::loaded) {
    save_record.number("best", best_score);
  }
}

// Write the best score to the save file.
void save_best_score() {
  save_record.set("best", best_score);
  sdk::write_record(save_file, save_record);
}

// The player picked up the coin: sparkle, play a sound, score a point and place a new coin.
void collect_coin() {
  sdk::Transform2D *place = game.world.get<sdk::Transform2D>(coin);
  show_sparkle(blit::Point(static_cast<int>(place->x), static_cast<int>(place->y)));
  play_sound("coin");
  game.world.destroy(coin);
  score = score + 1;
  spawn_coin();
}

// A slime touched the player: play a sound, keep a new best score and show the menu.
void game_over() {
  playing = false;
  round_over = true;
  play_sound("hit");
  if(score > best_score) {
    best_score = score;
    save_best_score();
  }
  remove_all_slimes();
  show_menu(true);
}

// Called when the player starts touching another box. Its category says what it is.
void on_player_touched(sdk::Entity other) {
  const sdk::BoxCollider2D *shape = game.world.get<sdk::BoxCollider2D>(other);
  if(shape == nullptr || !playing) {
    return;
  }
  uint32_t category = shape->category;
  if(category == coin_category) {
    collect_coin();
  }
  if(category == enemy_category) {
    game_over();
  }
}

// Find the Enemy and Coin boxes the player started touching in this update.
void check_touches() {
  sdk::CollisionMask mask = sdk::collision_bit(enemy_category) | sdk::collision_bit(coin_category);
  const std::vector<sdk::OverlapEvent> &events = touches.update(game.world.find("player"), mask);
  for(size_t i = 0; i < events.size(); i++) {
    if(events[i].phase == sdk::OverlapPhase::Enter) {
      on_player_touched(events[i].other);
    }
  }
}

// Start a new round: no slimes, no score, the player in the middle and one coin.
void new_game() {
  remove_all_slimes();
  game.world.destroy(coin);
  score = 0;
  sdk::Transform2D *position = game.position("player");
  blit::Size size = game.map_size();
  position->x = size.w / 2.0f;
  position->y = size.h / 2.0f;
  spawn_coin();
  next_slime_time = game_time + 1000;
  playing = true;
}

// The Play button was pressed: hide the menu and start a round.
void on_play_pressed() {
  show_menu(false);
  round_over = false;
  new_game();
}

// Draw the coin count and the best score at the top, and GAME OVER above the menu after a round.
void draw_hud() {
  char text[32];
  blit::screen.pen = blit::Pen(0, 0, 0, 160);
  blit::screen.rectangle(blit::Rect(0, 0, 320, 14));
  blit::screen.pen = blit::Pen(255, 255, 255);
  std::snprintf(text, sizeof(text), "Coins: %d", score);
  blit::screen.text(text, blit::minimal_font, blit::Point(6, 4));
  std::snprintf(text, sizeof(text), "Best: %d", best_score);
  blit::screen.text(text, blit::minimal_font, blit::Point(314, 4), true, blit::TextAlign::top_right);
  if(round_over) {
    blit::screen.pen = blit::Pen(255, 96, 96);
    blit::screen.text("GAME OVER", blit::outline_font, blit::Point(160, 44), true, blit::TextAlign::center_center);
  }
}

// Choose the screen size, load the scene, the controls, the sounds, the sparkle and the best score.
void init() {
  blit::set_screen_mode(blit::ScreenMode::hires, blit::Size(320, 240));
  ready = game.open();
  if(ready) {
    register_actions();
    sounds_ready = sounds.load("assets/audio/cues.audio.json", game);
    sparkle_ready = sparkle.load("assets/vfx/sparkle.vfx.json", game);
    load_best_score();
  }
}

// Called 100 times a second: advance the sparkle, handle the menu, then run the round.
void update(uint32_t time) {
  game_time = time;
  input.update();
  sdk::GameSceneUpdate frame = game.update(time);
  sparkle.update(game_time);
  if(frame.activated == "play") {
    on_play_pressed();
  }
  if(!ready || frame.paused || !playing) {
    return;
  }
  move_player();
  move_slimes();
  spawn_slimes_over_time();
  check_touches();
}

// Draw the arena and the sprites, then the sparkle, the menu and the HUD on top.
void render(uint32_t time) {
  blit::screen.pen = blit::Pen(0, 0, 0);
  blit::screen.clear();
  game.draw(time);
  sparkle.draw(blit::screen);
  game.draw_ui();
  draw_hud();
}
