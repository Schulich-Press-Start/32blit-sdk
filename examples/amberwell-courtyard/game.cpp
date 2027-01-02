#include "scene_3d_game.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace {
using namespace blit;
using namespace sdk;

constexpr uint32_t step_ms = blit::update_interval_ms;
constexpr float step = step_ms / 1000.0f;
constexpr float radians = 0.0174532925199433f;
constexpr uint32_t terrain_mask = 1;
constexpr int keeper_max = 5, sentinel_max = 7;
constexpr float body_spacing = 0.73f;
constexpr float sight_height = 0.53f;
// Seconds a swing, a pounce or a hit takes to blend in.
constexpr float quick_fade = 0.05f;

struct Strike {
  const char *clip;
  // Simulation ticks since the swing began.
  int duration, hit, buffer;
  int damage;
  float reach, lunge;
};
constexpr Strike combo[] = {
  {"sweep", 38, 17, 13, 1, 1.48f, 2.45f},
  {"return", 41, 18, 14, 1, 1.56f, 2.65f},
  {"crown", 62, 27, 24, 2, 1.79f, 3.40f},
};
constexpr int last_strike = int(sizeof(combo) / sizeof(*combo)) - 1;
constexpr int pounce_hit = 59, pounce_end = 108;
constexpr std::array<Vec3D, 3> patrol{{{1.85f, 0, -1.60f}, {4.50f, 0, -2.40f}, {3.98f, 0, .38f}}};

// The times of day MENU steps through. The sky sets the light's colour and direction from the time.
struct Look {
  const char *name;
  // Show the painted evening that the scene's Sky3D describes, or the sky the SDK works out for the time.
  bool painted;
  float time, clouds, lens_flare;
  float ambient, sunlight, exposure, bloom_threshold;
  float falling;
  WeatherKind3D kind;
  // How many flame particles each lantern has; 1 is a full fire.
  float flames;
  // The lamp in the arch shines.
  bool lamp;
};
constexpr Look looks[] = {
  {"SUNSET", true, 17.5f, .5f, .45f, 1.15f, .95f, 1.12f, .93f, 0, WeatherKind3D::Rain, .5f, false},
  {"NIGHT", false, 22, .25f, 0, .76f, .74f, 1.03f, .97f, 0, WeatherKind3D::Rain, .5f, true},
  {"SNOWY DAWN", false, 7, .55f, 0, .76f, .74f, 1.03f, .95f, .6f, WeatherKind3D::Snow, .4f, false},
  {"RAINY NOON", false, 12, .85f, 0, .76f, .74f, 1.03f, .90f, .7f, WeatherKind3D::Rain, .25f, false},
};
constexpr unsigned look_count = sizeof(looks) / sizeof(*looks);

enum class SentinelPhase { Patrol, Approach, Pounce, Stagger, Down };
struct Actor {
  Entity entity;
  Transform3D *pose = nullptr;
  Animator3D *animator = nullptr;
  // The fade_seconds set in the scene.
  float fade = 0;

  explicit operator bool() const { return pose && animator; }
};
struct Encounter {
  SentinelPhase phase = SentinelPhase::Patrol;
  int phase_tick = 0;
  unsigned waypoint = 1;
  int swing = -1, swing_tick = 0;
  int keeper_hp = keeper_max, sentinel_hp = sentinel_max;
  int stun = 0, spark_ticks = 0;
  bool next_swing = false;
};

GameScene game;
GameScene3D *view = nullptr;
Actor keeper, sentinel;
Entity impact, clear_chime;
Transform3D *camera_pose = nullptr, *spark_pose = nullptr;
CameraRig3D *orbit = nullptr;
Decal3D *spark = nullptr;
Encounter encounter;
// The scene's Sky3D as it was loaded.
Sky3D evening;
unsigned look = 0;
bool ready = false, bound = false, reset_failed = false;
bool clock_started = false, attack_edge = false;
uint32_t previous = 0, carry = 0;

Vec3D offset(const Transform3D &from, const Transform3D &to) {
  return {to.x - from.x, 0, to.z - from.z};
}

float horizontal_length(Vec3D v) { return std::sqrt(v.x*v.x + v.z*v.z); }

Vec3D forward(const Transform3D &pose) {
  return {-2.0f * pose.rotation_y * pose.rotation_w, 0,
          2.0f * pose.rotation_y * pose.rotation_y - 1.0f};
}

void face(Transform3D &pose, Vec3D heading) {
  if (heading.x == 0 && heading.z == 0) return;
  const auto half = 0.5f * std::atan2(-heading.x, -heading.z);
  pose.rotation_y = std::sin(half);
  pose.rotation_w = std::cos(half);
}

// Walking and standing blend over the time set in the scene. Clips that play once are attacks and
// hits: they blend faster, so that they look as quick as they are.
void animate(Actor &actor, const char *clip, bool loop = true, float speed = 1) {
  actor.animator->fade_seconds = loop ? actor.fade : std::min(actor.fade, quick_fade);
  set_text(actor.animator->clip, clip);
  actor.animator->loop = loop;
  actor.animator->speed = speed;
}

Actor find_actor(const char *name) {
  const auto id = game.world.find(name);
  auto *animator = game.world.get<Animator3D>(id);
  return {id, game.world.get<Transform3D>(id), animator, animator ? animator->fade_seconds : 0};
}

void show_look() {
  const auto &chosen = looks[look];
  const auto camera = game.world.find("camera");
  auto *sky = game.world.get<Sky3D>(game.world.find("sky"));
  auto *weather = game.world.get<Weather3D>(game.world.find("weather"));
  auto *light = game.world.get<Light3D>(game.world.find("golden_hour"));
  auto *effects = game.world.get<PostFx3D>(camera);
  if (!sky || !weather || !light || !effects) return;
  // The painted sky stays loaded while another look is on.
  *sky = chosen.painted ? evening : Sky3D{};
  sky->sunset_yaw = evening.sunset_yaw;
  sky->time = chosen.time;
  sky->clouds = chosen.clouds;
  sky->lens_flare = chosen.lens_flare;
  light->ambient = chosen.ambient;
  light->intensity = chosen.sunlight;
  effects->exposure = chosen.exposure;
  effects->bloom_threshold = chosen.bloom_threshold;
  weather->enabled = chosen.falling > 0;
  weather->kind = chosen.kind;
  weather->amount = chosen.falling;
  // The lanterns have roofs: in rain and snow they burn with fewer flames, but do not go out.
  for (const char *name : {"west_flame", "east_flame", "arch_flame"}) {
    if (auto *flame = game.world.get<ParticleEmitter3D>(game.world.find(name))) flame->amount = chosen.flames;
  }
  const auto lamp = game.world.find("arch_lamp");
  if (auto *pool = game.world.get<Light3D>(lamp)) pool->enabled = chosen.lamp;
  if (auto *beam = game.world.get<LightBeam3D>(lamp)) beam->visible = chosen.lamp;
}

// Runs after every load. Loading also hands fallen characters back to their clips.
void bind_scene() {
  keeper = find_actor("keeper");
  sentinel = find_actor("sentinel");
  const auto camera = game.world.find("camera");
  orbit = game.world.get<CameraRig3D>(camera);
  camera_pose = game.world.get<Transform3D>(camera);
  impact = game.world.find("impact");
  spark_pose = game.world.get<Transform3D>(impact);
  spark = game.world.get<Decal3D>(impact);
  clear_chime = game.world.find("clear_chime");
  bound = keeper && sentinel && orbit && camera_pose && spark_pose && spark;
  encounter = {};
  reset_failed = clock_started = attack_edge = false;
  if (const auto *sky = game.world.get<Sky3D>(game.world.find("sky"))) evening = *sky;
  carry = 0;
  show_look();
}

bool clear_between(const Transform3D &from, Vec3D delta, float distance) {
  if (distance <= 0.001f) return true;
  SceneQueryHit3D hit;
  return !view->scene().raycast_3d({from.x, from.y + sight_height, from.z}, delta, distance,
                                  terrain_mask, hit);
}

bool in_arc(const Transform3D &from, Vec3D delta, float distance, float min_cos) {
  const auto facing = forward(from);
  return facing.x*delta.x + facing.z*delta.z >= min_cos*distance;
}

// Neither actor is a dynamic rigid body. Give both capsules a shared no-overlap distance
// while leaving world contacts, ground snapping and step-up to Scene3D.
float move_actor(const Actor &actor, Vec3D velocity, const Actor &other, bool other_up) {
  if (other_up && (velocity.x != 0 || velocity.z != 0)) {
    const auto d = offset(*actor.pose, *other.pose);
    const auto distance = horizontal_length(d);
    if (distance > 0) {
      const auto dx = d.x / distance, dz = d.z / distance;
      const auto toward = velocity.x*dx + velocity.z*dz;
      const auto allowed = std::max(0.0f, (distance-body_spacing)/step);
      if (toward > allowed) {
        velocity.x -= (toward - allowed)*dx;
        velocity.z -= (toward - allowed)*dz;
      }
    }
  }
  CharacterMove3D move;
  move.velocity = velocity;
  CharacterStep3D result;
  return view->scene().move_and_slide(actor.entity, move, step, result) ? horizontal_length(result.velocity) : 0;
}

void flash(const Transform3D &target, bool heavy) {
  spark_pose->x = target.x;
  spark_pose->y = target.y + .94f;
  spark_pose->z = target.z;
  spark->width = spark->height = heavy ? .97f : .65f;
  spark->visible = true;
  encounter.spark_ticks = 12;
  view->scene().play_audio(impact);
}

// Let a beaten character fall away from the hit, which lands on the chest. How the body falls is
// tuned in the scene, on each fighter's Ragdoll3D. A scene with no room for another ragdoll plays
// the fallen clip.
void collapse(Actor &actor, Vec3D away, float strength) {
  const auto &pose = *actor.pose;
  const auto length = std::max(horizontal_length(away), .001f);
  Ragdoll3DHit hit;
  hit.impulse = {away.x/length*strength, .3f*strength, away.z/length*strength};
  hit.impulse_point = {pose.x, pose.y + 1, pose.z};
  if (!view->scene().start_ragdoll(actor.entity, hit)) animate(actor, "down", false);
}

void start_swing(int index) {
  encounter.swing = index;
  encounter.swing_tick = 0;
  encounter.next_swing = false;
  auto &pose = *keeper.pose;
  const auto d = offset(pose, *sentinel.pose);
  const auto distance = horizontal_length(d);
  if (encounter.sentinel_hp && distance <= 2.2f && in_arc(pose, d, distance, .28f) &&
      clear_between(pose, d, distance)) face(pose, d);
  animate(keeper, combo[index].clip, false);
}

void set_sentinel(SentinelPhase phase) {
  encounter.phase = phase;
  encounter.phase_tick = 0;
}

void hit_sentinel(const Strike &strike) {
  const auto &hero = *keeper.pose;
  const auto &target = *sentinel.pose;
  const auto d = offset(hero, target);
  const auto distance = horizontal_length(d);
  if (!encounter.sentinel_hp || distance > strike.reach || std::abs(target.y-hero.y) > .65f ||
      !in_arc(hero, d, distance, .32f) || !clear_between(hero, d, distance)) return;
  encounter.sentinel_hp = std::max(0, encounter.sentinel_hp - strike.damage);
  flash(target, strike.damage > 1);
  if (encounter.sentinel_hp) {
    set_sentinel(SentinelPhase::Stagger);
    face(*sentinel.pose, {-d.x, 0, -d.z});
    // A finisher keeps the sentinel in its recoil pose longer.
    animate(sentinel, "stagger", false, strike.damage > 1 ? .75f : 1.0f);
  } else {
    set_sentinel(SentinelPhase::Down);
    collapse(sentinel, d, 5.5f);
    view->scene().play_audio(clear_chime);
  }
}

void hit_keeper(Vec3D d, float distance) {
  const auto &attacker = *sentinel.pose;
  if (!encounter.keeper_hp || distance > 1.51f || std::abs(keeper.pose->y-attacker.y) > .65f ||
      !in_arc(attacker, d, distance, .57f) || !clear_between(attacker, d, distance)) return;
  --encounter.keeper_hp;
  encounter.swing = -1;
  encounter.next_swing = false;
  encounter.stun = 26;
  face(*keeper.pose, {-d.x, 0, -d.z});
  flash(*keeper.pose, false);
  if (encounter.keeper_hp) animate(keeper, "stagger", false);
  else collapse(keeper, d, 3.2f);
}

void update_keeper(Point stick, bool attack) {
  auto &e = encounter;
  if (!e.keeper_hp) return;
  if (e.stun > 0) {
    const auto aim = forward(*keeper.pose);
    const auto back = e.stun > 18 ? -1.35f : 0.0f;
    move_actor(keeper, {aim.x*back, 0, aim.z*back}, sentinel, e.sentinel_hp > 0);
    --e.stun;
    return;
  }
  const float angle = orbit->yaw*radians;
  const float sine = std::sin(angle), cosine = std::cos(angle);
  const Vec3D heading{cosine*stick.x + sine*stick.y, 0, -sine*stick.x + cosine*stick.y};
  if (e.swing == -1 && attack) {
    face(*keeper.pose, heading);
    start_swing(0);
  }
  if (e.swing != -1) {
    const auto &strike = combo[e.swing];
    if (attack && e.swing < last_strike && e.swing_tick >= strike.buffer) e.next_swing = true;
    ++e.swing_tick;
    const auto aim = forward(*keeper.pose);
    const float speed = e.swing_tick >= strike.hit-8 && e.swing_tick <= strike.hit+3 ? strike.lunge : 0;
    move_actor(keeper, {aim.x*speed, 0, aim.z*speed}, sentinel, e.sentinel_hp > 0);
    if (e.swing_tick == strike.hit-6) view->scene().play_audio(keeper.entity);
    if (e.swing_tick == strike.hit) hit_sentinel(strike);
    if (e.swing_tick == strike.duration) {
      if (e.next_swing) start_swing(e.swing+1);
      else {
        e.swing = -1;
        animate(keeper, "idle");
      }
    }
    return;
  }
  const auto normal = stick.x && stick.y ? .70710678f : 1.0f;
  const auto speed = 3.65f * normal;
  face(*keeper.pose, heading);
  const auto actual = move_actor(keeper, {heading.x*speed, 0, heading.z*speed}, sentinel, e.sentinel_hp > 0);
  animate(keeper, actual > .19f ? "stride" : "idle");
}

void update_sentinel() {
  auto &e = encounter;
  auto &pose = *sentinel.pose;
  const auto d = offset(pose, *keeper.pose);
  const auto distance = horizontal_length(d);
  ++e.phase_tick;
  switch (e.phase) {
    case SentinelPhase::Down: return;
    case SentinelPhase::Stagger: {
      const auto aim = forward(pose);
      const auto speed = e.phase_tick <= 10 ? -1.7f : 0.0f;
      move_actor(sentinel, {aim.x*speed, 0, aim.z*speed}, keeper, e.keeper_hp > 0);
      if (e.phase_tick >= 35) set_sentinel(SentinelPhase::Approach);
      return;
    }
    case SentinelPhase::Pounce: {
      if (e.phase_tick < 43) face(pose, d);
      const auto aim = forward(pose);
      const auto speed = e.phase_tick >= 49 && e.phase_tick <= 64 ? 3.40f : 0.0f;
      move_actor(sentinel, {aim.x*speed, 0, aim.z*speed}, keeper, e.keeper_hp > 0);
      if (e.phase_tick == pounce_hit) {
        const auto contact = offset(pose, *keeper.pose);
        hit_keeper(contact, horizontal_length(contact));
      }
      if (e.phase_tick >= pounce_end) set_sentinel(SentinelPhase::Approach);
      return;
    }
    case SentinelPhase::Patrol:
    case SentinelPhase::Approach:
      break;
  }

  const auto alert_range = e.phase == SentinelPhase::Approach ? 6.0f : 4.65f;
  if (e.keeper_hp && distance < alert_range && clear_between(pose, d, distance)) {
    face(pose, d);
    if (distance < 1.26f) {
      set_sentinel(SentinelPhase::Pounce);
      animate(sentinel, "pounce", false);
    } else {
      e.phase = SentinelPhase::Approach;
      const auto speed = 2.15f / distance;
      const auto actual = move_actor(sentinel, {d.x*speed, 0, d.z*speed}, keeper, true);
      animate(sentinel, actual > .16f ? "stride" : "idle", true, 1.20f);
    }
  } else {
    e.phase = SentinelPhase::Patrol;
    const auto &waypoint = patrol[e.waypoint];
    const Vec3D to{waypoint.x - pose.x, 0, waypoint.z - pose.z};
    const auto left = horizontal_length(to);
    if (left < .14f) {
      e.waypoint = (e.waypoint+1) % patrol.size();
      animate(sentinel, "idle", true, .92f);
    } else {
      face(pose, to);
      const auto speed = 1.03f / left;
      const auto actual = move_actor(sentinel, {to.x*speed, 0, to.z*speed}, keeper, e.keeper_hp > 0);
      animate(sentinel, actual > .16f ? "stride" : "idle", true, .92f);
    }
  }
}

void update_spark() {
  auto &ticks = encounter.spark_ticks;
  if (ticks == 0) return;
  if (--ticks == 0) {
    spark->visible = false;
    return;
  }
  // Bias the vertical billboard toward the camera so the hit appears in front of the actor.
  const auto d = offset(*spark_pose, *camera_pose);
  const auto length = horizontal_length(d);
  if (length > .1f && ticks == 11) {
    spark_pose->x += .38f * d.x/length;
    spark_pose->z += .38f * d.z/length;
  }
  spark_pose->rotation_x = camera_pose->rotation_x;
  spark_pose->rotation_y = camera_pose->rotation_y;
  spark_pose->rotation_z = camera_pose->rotation_z;
  spark_pose->rotation_w = camera_pose->rotation_w;
  spark_pose->y += .020f;
}

void meter(int x, int y, int value, int total, Pen filled) {
  for (int i = 0; i < total; ++i) {
    screen.pen = i < value ? filled : Pen(78,57,65);
    screen.rectangle(Rect(x + i*10, y, 8, 3));
  }
}

}

void init() {
  if (!sdk::set_screen_mode_3d()) return;
  static sdk::GameScene3D scene(game);
  view = &scene;
  ready = game.open(bind_scene);
}

void update(uint32_t time) {
  using namespace blit;
  if (!view) return;
  if (button_just_pressed(Button::B)) {
    if (game.open(bind_scene)) ready = true;
    else reset_failed = true;
    return;
  }
  if (!ready || !bound) return;
  if (button_just_pressed(Button::MENU)) {
    look = (look + 1) % look_count;
    show_look();
  }
  if (!clock_started) {
    previous = time;
    clock_started = true;
  }
  carry += std::min(time - previous, uint32_t(80));
  previous = time;
  attack_edge |= button_just_pressed(Button::A);
  const auto stick = held_dpad();
  const int turn = int(button_held(Button::X)) - int(button_held(Button::Y));
  while (carry >= step_ms) {
    orbit->yaw = std::remainder(orbit->yaw + float(turn)*1.24f, 360.0f);
    update_keeper(stick, attack_edge);
    attack_edge = false;
    update_sentinel();
    update_spark();
    carry -= step_ms;
  }
  game.update(time);
}

void render(uint32_t time) {
  using namespace blit;
  const int width = sdk::Renderer3D::screen_width();
  const int height = sdk::Renderer3D::screen_height();
  if (!ready || !bound) {
    screen.pen = Pen(35,25,35);
    screen.clear();
    if (!ready && view) game.draw(time);
    else {
      screen.pen = Pen(255,230,190);
      screen.text("AMBERWELL / SCENE INCOMPLETE", minimal_font, Point(8, 8));
    }
    return;
  }
  if (!view->render_or_report(screen, Point(8,48))) return;
  screen.pen = Pen(35,25,35);
  screen.rectangle(Rect(0,0,width,23));
  screen.rectangle(Rect(0,height-15,width,15));
  screen.pen = Pen(249,218,165);
  screen.text("AMBERWELL COURTYARD", minimal_font, Point(8,5));
  screen.text("SENTINEL", minimal_font, Point(width-76,5));
  screen.text("MENU", minimal_font, Point(122,5));
  screen.text(looks[look].name, minimal_font, Point(150,5));
  meter(8,16,encounter.keeper_hp,keeper_max,Pen(110,204,182));
  meter(width-76,16,encounter.sentinel_hp,sentinel_max,Pen(233,135,90));
  screen.pen = Pen(249,218,165);
  const char *status = "PAD/WASD MOVE  X/Y (C/V) ORBIT  A/Z STRIKE  B (X) RESET";
  if (reset_failed) status = "RESET FAILED / ACTIVE COURTYARD KEPT";
  else if (!encounter.keeper_hp) status = "KEEPER DOWN / B (X) TO TRY AGAIN";
  else if (!encounter.sentinel_hp) status = "COURTYARD CLEARED / B (X) TO SPAR AGAIN";
  else if (encounter.phase == SentinelPhase::Pounce && encounter.phase_tick < 49)
    status = "SENTINEL WINDUP / MOVE CLEAR OR INTERRUPT";
  else if (encounter.swing != -1) {
    constexpr const char *labels[]{"1 / SWEEP", "2 / RETURN", "3 / CROWN"};
    status = labels[encounter.swing];
    if (encounter.swing < last_strike && encounter.swing_tick >= combo[encounter.swing].buffer)
      screen.text(encounter.next_swing ? "CHAIN READY" : "TAP A/Z TO CHAIN", minimal_font,
                  Point(width-92,height-11));
  }
  screen.text(status, minimal_font, Point(8,height-11));
}
