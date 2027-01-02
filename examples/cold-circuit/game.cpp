#include "first_person_controls.hpp"
#include "font_asset.hpp"
#include "scene_3d_game.hpp"
#include "scene.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <string_view>

namespace {
using sdk::Entity;
using sdk::Vec3D;
using blit::Pen;
using blit::Point;
using blit::Rect;

// The HUD is laid out for 320x240. Screen pixels per layout pixel: 2 when "output_scale" in blit-project.json is 2.
const int hud_scale = sdk::Renderer3D::output_scale();
constexpr int width = 320, height = 240;
constexpr float radians = .01745329252f;
constexpr unsigned architecture = 0, player_category = 1, warden_category = 2, relay_category = 3;
constexpr unsigned player_shot_mask = (1u << architecture) | (1u << warden_category) | (1u << relay_category);
constexpr unsigned warden_shot_mask = (1u << architecture) | (1u << player_category);
constexpr int max_shield = 4, warden_hull = 3, relay_charge = 3;
// A beaten warden lies on the floor this many seconds before it vanishes.
constexpr float wreck_seconds = 5;

sdk::GameScene game;
sdk::GameScene3D *view = nullptr;
sdk::Reprojection3D *frames = nullptr;
// Both outlive a restart, so the chosen layout stays.
fps::Controls controls;
fps::InputReader input;
// A short message after a change of the buttons or of the frame mode.
const char *note = nullptr;
uint32_t note_until = 0;
// Drawn for the doubled screen; the SDK's smaller font fits the 320x240 one.
sdk::FontAsset hud_font;

struct Pulse {
  Entity entity;
  Vec3D direction;
  float remaining = 0;
};

struct Run {
  Entity player, camera, intake, vault, warden, relay, beam, shot, impact, clear;
  std::array<Entity, 6> scorch{};
  std::array<Entity, 3> sparks{};
  std::array<Pulse, 3> pulses{};
  Pulse hostile{};
  unsigned next_scorch = 0, next_sparks = 0;
  int shield = max_shield, hull = warden_hull, charge = relay_charge;
  uint32_t previous_time = 0;
  float shot_timer = 0, heat = 0, charge_timer = 0, enemy_cooldown = 0;
  float recoil = 0, bob = 0, stride = 0, hurt = 0, hit = 0, blocked = 0, patrol = 0, wreck = 0;
  blit::Vec2 mouse{};
  bool tracked_mouse = false, venting = false;
} run;

bool loaded = false;

Vec3D add_scaled(Vec3D p, Vec3D dir, float distance) {
  return {p.x + dir.x * distance, p.y + dir.y * distance, p.z + dir.z * distance};
}

Vec3D between(Vec3D from, Vec3D to) { return {to.x - from.x, to.y - from.y, to.z - from.z}; }
float length(Vec3D v) { return std::sqrt(v.x*v.x + v.y*v.y + v.z*v.z); }

sdk::Scene3D &scene() { return view->scene(); }

template<class Component> Component &component(Entity entity) { return *game.world.get<Component>(entity); }

Vec3D position(Entity entity) {
  const auto &pose = component<sdk::Transform3D>(entity);
  return {pose.x, pose.y, pose.z};
}

void place(Entity entity, Vec3D p) {
  auto &pose = component<sdk::Transform3D>(entity);
  pose.x = p.x;
  pose.y = p.y;
  pose.z = p.z;
}

Entity room_at(float z) { return z >= 0 ? run.intake : run.vault; }

void assign_room(Entity entity, float z) {
  component<sdk::ZoneMember3D>(entity).zone = room_at(z);
}

void setup_scene() {
  run = {};
  run.player = game.world.find("operator");
  run.camera = game.world.find("visor");
  run.intake = game.world.find("intake");
  run.vault = game.world.find("vault");
  run.warden = game.world.find("warden");
  run.relay = game.world.find("relay");
  run.beam = game.world.find("relay_beam");
  run.shot = game.world.find("shot");
  run.impact = game.world.find("impact");
  run.clear = game.world.find("clear");
  run.hostile.entity = game.world.find("hostile_pulse");
  for (unsigned i = 0; i < run.scorch.size(); ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "scorch_%u", i);
    run.scorch[i] = game.world.find(name);
  }
  for (unsigned i = 0; i < run.sparks.size(); ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "sparks_%u", i);
    run.sparks[i] = game.world.find(name);
  }
  for (unsigned i = 0; i < run.pulses.size(); ++i) {
    char name[16];
    std::snprintf(name, sizeof(name), "pulse_%u", i);
    run.pulses[i].entity = game.world.find(name);
  }
  frames->set_ground({0, -4, 4, -10, 8});
}

bool same(Entity a, Entity b) {
  return a.index() == b.index() && a.generation() == b.generation();
}

void quaternion_from_cross(sdk::Transform3D &pose, Vec3D cross, float dot) {
  const float w = 1 + dot;
  const float n = std::sqrt(cross.x * cross.x + cross.y * cross.y + cross.z * cross.z + w * w);
  if (n < .0001f) {
    // X is perpendicular to both the local +Y of a pulse and +Z of a decal.
    pose.rotation_x = 1;
    pose.rotation_y = pose.rotation_z = pose.rotation_w = 0;
  } else {
    pose.rotation_x = cross.x / n;
    pose.rotation_y = cross.y / n;
    pose.rotation_z = cross.z / n;
    pose.rotation_w = w / n;
  }
}

// Turn the local +Y axis, the long side of a pulse and the way particles fly, along a unit vector.
void point_up_along(sdk::Transform3D &pose, Vec3D direction) {
  quaternion_from_cross(pose, {direction.z, 0, -direction.x}, direction.y);
}

void mark_surface(const sdk::SceneQueryHit3D &hit) {
  const Entity mark = run.scorch[run.next_scorch];
  run.next_scorch = (run.next_scorch + 1) % run.scorch.size();
  const Vec3D n = hit.normal;
  place(mark, hit.point);
  assign_room(mark, hit.point.z + n.z * .02f);
  quaternion_from_cross(component<sdk::Transform3D>(mark), {-n.y, n.x, 0}, n.z);
  component<sdk::Decal3D>(mark).visible = true;
}

// Sparks fly away from what a shot hit. One emitter has room for two bursts at a time, so a few of them
// take turns.
void throw_sparks(const sdk::SceneQueryHit3D &hit) {
  const Entity sparks = run.sparks[run.next_sparks];
  run.next_sparks = (run.next_sparks + 1) % run.sparks.size();
  const Vec3D p = add_scaled(hit.point, hit.normal, .03f);
  place(sparks, p);
  assign_room(sparks, p.z);
  point_up_along(component<sdk::Transform3D>(sparks), hit.normal);
  scene().burst_particles(sparks);
}

void hide_pulse(Pulse &pulse) {
  pulse.remaining = 0;
  component<sdk::MeshRenderer3D>(pulse.entity).visible = false;
  component<sdk::Light3D>(pulse.entity).enabled = false;
}

void launch(Pulse &pulse, Vec3D p, Vec3D direction) {
  pulse.direction = direction;
  pulse.remaining = 23.f;
  place(pulse.entity, p);
  assign_room(pulse.entity, p.z);
  point_up_along(component<sdk::Transform3D>(pulse.entity), direction);
  component<sdk::MeshRenderer3D>(pulse.entity).visible = true;
  component<sdk::Light3D>(pulse.entity).enabled = true;
}

// The warden's engines stop: it falls the way the last shot pushed it. How it falls is tuned in the
// scene, on the warden's Ragdoll3D.
void drop_warden(const sdk::SceneQueryHit3D &hit, Vec3D shot) {
  sdk::Ragdoll3DHit push;
  push.impulse = {shot.x * 2.6f, .8f, shot.z * 2.6f};
  // Hit one side harder than the other, so it also spins.
  push.impulse_point = hit.point;
  scene().start_ragdoll(run.warden, push);
  run.wreck = wreck_seconds;
  run.charge_timer = 0;
  // Its power is gone too, whatever colour it was charging in.
  auto &hull = component<sdk::MeshRenderer3D>(run.warden);
  hull.r = hull.g = 120;
  hull.b = 135;
  hull.reflection_strength = .35f;
  // Neither capsule movement nor either weapon queries category 31.
  component<sdk::Collider3D>(run.warden).category = 31;
  scene().stop_audio(run.warden);
}

// This also runs after the mission has ended, so a wreck never stays behind.
void remove_wreck(float dt) {
  if (run.wreck <= 0) return;
  run.wreck -= dt;
  if (run.wreck <= 0) component<sdk::MeshRenderer3D>(run.warden).visible = false;
}

void impact(const sdk::SceneQueryHit3D &hit, Vec3D shot, bool hostile) {
  place(run.impact, hit.point);
  scene().play_audio(run.impact);
  if (hit.category != player_category) throw_sparks(hit);
  switch (hit.category) {
  case architecture:
    mark_surface(hit);
    break;
  case player_category:
    --run.shield;
    run.hurt = .42f;
    break;
  case warden_category:
    run.hit = .20f;
    if (--run.hull == 0) drop_warden(hit, shot);
    break;
  case relay_category:
    if (run.hull) {
      run.blocked = .80f;
    } else if (run.charge > 0) {
      run.hit = .20f;
      if (--run.charge == 0) {
        auto &shell = component<sdk::MeshRenderer3D>(run.relay);
        shell.r = 65; shell.g = 75; shell.b = 93;
        component<sdk::Light3D>(run.relay).enabled = false;
        component<sdk::LightBeam3D>(run.beam).visible = false;
        scene().stop_audio(run.relay);
        scene().play_audio(run.clear);
      } else {
        component<sdk::Light3D>(run.relay).intensity = .2f + .2f * run.charge;
      }
    }
    break;
  }
  if (hostile) run.enemy_cooldown = .65f;
}

void travel_pulse(Pulse &pulse, float dt, bool hostile = false) {
  if (pulse.remaining <= 0) return;
  const float travel = std::min(pulse.remaining, dt * (hostile ? 7.8f : 34.f));
  const Vec3D from = position(pulse.entity);
  sdk::SceneQueryHit3D hit;
  if (scene().raycast_3d(from, pulse.direction, travel, hostile ? warden_shot_mask : player_shot_mask,
                         hit, hostile ? run.warden : run.player)) {
    hide_pulse(pulse);
    impact(hit, pulse.direction, hostile);
    return;
  }
  const Vec3D next = add_scaled(from, pulse.direction, travel);
  place(pulse.entity, next);
  if ((from.z >= 0) != (next.z >= 0)) assign_room(pulse.entity, next.z);
  pulse.remaining -= travel;
  if (pulse.remaining <= 0) hide_pulse(pulse);
}

void advance_warden(float dt, Vec3D eye) {
  if (run.hull <= 0) return;
  run.patrol += dt;
  const Vec3D nose{2.25f * std::sin(run.patrol * .91f), 1.46f + .08f * std::sin(run.patrol * 3.f),
                   -5.15f - .29f * std::cos(run.patrol * 1.71f)};
  place(run.warden, nose);
  auto &pose = component<sdk::Transform3D>(run.warden);
  const Vec3D line = between(nose, eye);
  const float half_yaw = .5f * std::atan2(line.x, line.z);
  pose.rotation_y = std::sin(half_yaw);
  pose.rotation_w = std::cos(half_yaw);

  auto &hull = component<sdk::MeshRenderer3D>(run.warden);
  hull.b = run.charge_timer > 0 ? 120 : 255;
  if (run.hostile.remaining > 0 || run.enemy_cooldown > 0) return;
  float distance = length(line);
  if (distance > 13.f) return;
  sdk::SceneQueryHit3D obstruction;
  if (!scene().raycast_3d(nose, line, distance, warden_shot_mask, obstruction, run.warden)
      || !same(obstruction.entity, run.player)) {
    if (run.charge_timer > 0) {
      run.charge_timer = 0;
      scene().stop_audio(run.warden);
      run.enemy_cooldown = .22f;
    }
    return;
  }
  if (run.charge_timer == 0) {
    run.charge_timer = .51f;
    scene().play_audio(run.warden);
    return;
  }
  run.charge_timer -= dt;
  if (run.charge_timer <= 0) {
    run.charge_timer = 0;
    launch(run.hostile, nose, {line.x / distance, line.y / distance, line.z / distance});
  }
}

void gameplay(const fps::Output &pad, float dt) {
  auto &rig = component<sdk::CameraRig3D>(run.camera);
  rig.yaw -= pad.turn;
  rig.pitch += pad.look;
  if (blit::pointer.active && run.tracked_mouse) {
    // The pointer moves in screen pixels, so a doubled screen halves the turn for each.
    rig.yaw -= (blit::pointer.position.x - run.mouse.x) * .32f / hud_scale;
    rig.pitch -= (blit::pointer.position.y - run.mouse.y) * .28f / hud_scale;
  }
  run.tracked_mouse = blit::pointer.active;
  run.mouse = blit::pointer.position;
  rig.yaw = std::remainder(rig.yaw, 360.f);
  rig.pitch = std::clamp(rig.pitch, rig.min_pitch, rig.max_pitch);

  const float angle = rig.yaw * radians;
  const Vec3D forward{-std::sin(angle), 0, -std::cos(angle)};
  const Vec3D right{-forward.z, 0, forward.x};
  sdk::CharacterMove3D move;
  move.velocity = {3.85f * (forward.x*pad.forward + right.x*pad.side), 0,
                   3.85f * (forward.z*pad.forward + right.z*pad.side)};
  sdk::CharacterStep3D moved;
  scene().move_and_slide(run.player, move, dt, moved);
  const float speed = std::hypot(moved.velocity.x, moved.velocity.z);
  run.stride = std::remainder(run.stride + speed * 2.8f * dt, 6.2831853f);
  run.bob += (std::min(speed / 3.85f, 1.f) - run.bob) * std::min(dt * 13.f, 1.f);

  run.shot_timer -= dt;
  run.enemy_cooldown -= dt;
  run.recoil = std::max(0.f, run.recoil - dt * 5.2f);
  run.hurt = std::max(0.f, run.hurt - dt);
  run.hit = std::max(0.f, run.hit - dt);
  run.blocked = std::max(0.f, run.blocked - dt);
  const bool firing = pad.fire || blit::pointer.down;
  run.heat = std::max(0.f, run.heat - dt * (run.venting ? .59f : firing ? .17f : .45f));
  if (run.venting && run.heat < .25f) run.venting = false;
  const Vec3D eye = add_scaled(position(run.player), {0, 1, 0}, rig.eye_height);

  for (auto &pulse : run.pulses) travel_pulse(pulse, dt);
  if (run.charge == 0) {
    hide_pulse(run.hostile);
    return;
  }
  travel_pulse(run.hostile, dt, true);
  if (run.shield <= 0) return;
  advance_warden(dt, eye);
  if (firing && !run.venting && run.shot_timer <= 0) {
    for (auto &pulse : run.pulses) {
      if (pulse.remaining > 0) continue;
      const float pitch = rig.pitch * radians;
      const float scale = std::cos(pitch);
      launch(pulse, eye, {forward.x * scale, std::sin(pitch), forward.z * scale});
      scene().play_audio(run.shot);
      run.recoil = 1.f;
      run.shot_timer = .205f;
      run.heat = std::min(1.f, run.heat + .235f);
      run.venting = run.heat >= 1.f;
      break;
    }
  }
}

const Pen cyan(132, 235, 248), white(231, 244, 249), ink(7, 15, 29, 229);
const Pen quiet(129, 158, 178), orange(255, 164, 95), deep(33, 54, 72);

void rect(Pen color, int x, int y, int w, int h) {
  blit::screen.pen = color;
  blit::screen.rectangle(Rect(x * hud_scale, y * hud_scale, w * hud_scale, h * hud_scale));
}

void text(std::string_view value, int x, int y, Pen color = white) {
  blit::screen.pen = color;
  blit::screen.text(value, hud_scale > 1 ? hud_font.font() : blit::minimal_font, Point(x * hud_scale, y * hud_scale));
}

// A line as thick as one layout pixel.
void line(Point from, Point to) {
  for (int y = 0; y < hud_scale; ++y)
    for (int x = 0; x < hud_scale; ++x)
      blit::screen.line(from * hud_scale + Point(x, y), to * hud_scale + Point(x, y));
}

// "at" is in screen pixels, so that the receiver moves smoothly; its corners are layout pixels.
void triangle(Point at, Pen pen, Point a, Point b, Point c) {
  blit::screen.pen = pen;
  blit::screen.triangle(at + a * hud_scale, at + b * hud_scale, at + c * hud_scale);
}

void quad(Point at, Pen pen, Point a, Point b, Point c, Point d) {
  triangle(at, pen, a, b, c);
  triangle(at, pen, a, c, d);
}

// Draw the compact faceted receiver in screen space, after world reprojection and bloom.
// A camera-attached world mesh would smear during a warp, including while standing still and firing.
void receiver() {
  const float scale = float(hud_scale);
  const Point at(227 * hud_scale + int(4.f * scale * run.bob * std::sin(run.stride)) + int(8.f * scale * run.recoil),
                 186 * hud_scale + int(3.f * scale * run.bob * std::cos(run.stride * 2.f)) + int(7.f * scale * run.recoil));
  quad(at, Pen(10, 18, 30), {-16, 5}, {6, -17}, {58, 13}, {71, 48});
  quad(at, Pen(64, 87, 107), {-13, 5}, {7, -13}, {50, 9}, {29, 25});
  quad(at, Pen(33, 49, 72), {-13, 5}, {29, 25}, {35, 38}, {-7, 20});
  quad(at, Pen(24, 35, 55), {29, 25}, {50, 9}, {68, 46}, {35, 46});
  quad(at, Pen(120, 144, 164), {7, -13}, {17, -9}, {41, 5}, {32, 7});
  quad(at, Pen(19, 38, 51), {-14, 4}, {-3, -6}, {17, 2}, {7, 13});
  quad(at, run.venting ? orange : cyan, {-11, 5}, {-6, 1}, {9, 8}, {4, 12});
  quad(at, Pen(76, 100, 120), {29, 26}, {48, 16}, {56, 27}, {37, 37});
  quad(at, Pen(18, 33, 47), {33, 28}, {47, 21}, {52, 27}, {38, 34});
  if (run.recoil > .82f) {
    triangle(at, Pen(90, 231, 255, 175), {-12, 8}, {-38, -9}, {-12, 0});
    triangle(at, Pen(239, 255, 246, 235), {-10, 7}, {-23, 1}, {-15, 0});
  }
}

void show_note(const char *message, uint32_t time) {
  note = message;
  note_until = time + 2500;
}

void draw_hud() {
  if (run.hurt > 0) {
    const Pen damage(242, 64, 50, uint8_t(124.f * run.hurt / .42f));
    rect(damage, 0, 0, 12, height);
    rect(damage, width - 12, 0, 12, height);
  }
  receiver();
  rect(ink, 0, 0, width, 31);
  rect(deep, 0, 30, width, 1);
  text("COLD CIRCUIT / 07", 10, 6, cyan);
  text(position(run.player).z >= 0 ? "INTAKE" : "RELAY VAULT", 10, 18, quiet);
  text("SHIELD", 144, 6, quiet);
  for (int i = 0; i < max_shield; ++i)
    rect(i < run.shield ? (run.shield == 1 ? orange : cyan) : deep, 144 + i*11, 21, 8, 4);
  text(run.venting ? "VENTING" : "COIL HEAT", 237, 6, run.venting ? orange : quiet);
  rect(deep, 237, 21, 71, 4);
  if (run.heat > .015f) rect(run.heat > .73f ? orange : cyan, 237, 21, int(71 * run.heat), 4);

  const Point center(width / 2, height / 2);
  blit::screen.pen = run.blocked > 0 ? orange : (run.hit > 0 ? white : cyan);
  line(center + Point(-9, 0), center + Point(-4, 0));
  line(center + Point(4, 0), center + Point(9, 0));
  line(center + Point(0, -9), center + Point(0, -4));
  line(center + Point(0, 4), center + Point(0, 9));
  if (run.hit > 0) {
    for (int dx : {-1, 1}) for (int dy : {-1, 1})
      line(center + Point(dx * 7, dy * 7), center + Point(dx * 4, dy * 4));
  }
  if (run.charge_timer > 0 && run.hull > 0) {
    rect(ink, 97, 40, 126, 14);
    text("!  WARDEN CHARGING", 104, 43, orange);
  }

  rect(ink, 0, height - 40, width, 40);
  rect(deep, 0, height - 40, width, 1);
  const char *objective = run.hull ? (run.blocked > 0 ? "WARDEN LINK ACTIVE / RELAY SHIELDED" : "BREACH VAULT / DISABLE WARDEN")
                                 : "WARDEN DOWN / SHOOT RELAY CORE";
  text(objective, 10, height - 34, run.blocked > 0 ? orange : cyan);
  const int cells = run.hull ? run.hull : run.charge;
  for (int i = 0; i < 3; ++i) rect(i < cells ? orange : deep, 274 + i*12, height - 31, 8, 4);
  const bool classic = controls.layout() == fps::Layout::Classic;
  text(classic ? "D-PAD (WASD) WALK+TURN   B (X) SIDESTEP" : "D-PAD (WASD) WALK   X B Y A (ARROWS, MOUSE) AIM", 10, height - 22, quiet);
  text(classic ? "X Y (C V) AIM   A (Z, CLICK) FIRE   L2 (B) LAYOUT" : "R (SPACE, CLICK) FIRE   L2 (B) LAYOUT", 10, height - 11, quiet);

  if (run.shield == 0 || run.charge == 0) {
    rect(ink, 39, 82, 242, 76);
    rect(run.shield == 0 ? orange : cyan, 39, 82, 242, 2);
    text(run.shield == 0 ? "SUIT OFFLINE" : "RELAY OFFLINE", 52, 96);
    text(run.shield == 0 ? "Break line of sight when the Warden charges." : "Vault secured. No active contacts.", 52, 115, quiet);
    text("B (X)   RESTART", 52, 136, cyan);
  }
}
}

void init() {
  if (!sdk::set_screen_mode_3d()) return;
  static sdk::GameScene3D native(game);
  view = &native;
  sdk::ReprojectionSettings3D settings;
  // Every frame is a real render, shown one frame later.
  settings.mode = sdk::ReprojectionMode3D::Overlap;
  static sdk::Reprojection3D compositor(native.scene(), settings);
  frames = &compositor;
  native.attach(frames);
  loaded = game.open(setup_scene);
  if (hud_scale > 1) hud_font.load("assets/hud.font", game);
}

// The screen did not fit: the handheld's panel, or the one chosen with --panel, is smaller.
void report_small_panel() {
  char message[48];
  std::snprintf(message, sizeof(message), "This game needs\na %dx%d screen.", width * hud_scale, height * hud_scale);
  blit::screen.pen = Pen(0, 0, 0);
  blit::screen.clear();
  blit::screen.pen = Pen(255, 255, 255);
  blit::screen.text(message, blit::minimal_font, Point(8, 8));
}

void update(uint32_t time) {
  if (!view) return;
  const bool over = loaded && (run.shield <= 0 || run.charge <= 0);
  if (blit::button_just_pressed(blit::Button::HOME) || (over && blit::button_just_pressed(blit::Button::B))) {
    if (game.open(setup_scene)) loaded = true;
    return;
  }
  if (!loaded) return;
  if (blit::button_just_pressed(blit::Button::JOYSTICK)) {
    const bool overlap = frames->mode() == sdk::ReprojectionMode3D::Off;
    frames->set_mode(overlap ? sdk::ReprojectionMode3D::Overlap : sdk::ReprojectionMode3D::Off);
    show_note(overlap ? "FRAMES / OVERLAP" : "FRAMES / NO OVERLAP", time);
  }
  const float dt = run.previous_time ? std::min<uint32_t>(time - run.previous_time, 40) * .001f : .01f;
  run.previous_time = time;
  const auto pad = controls.update(input.read(controls.layout()), dt);
  if (pad.layout_changed)
    show_note(controls.layout() == fps::Layout::Classic ? "BUTTONS / CLASSIC" : "BUTTONS / FACE AIM", time);
  if (dt > 0 && !over) gameplay(pad, dt);
  remove_wreck(dt);
  game.update(time);
}

void render(uint32_t time) {
  if (!view) {
    report_small_panel();
    return;
  }
  if (!loaded) {
    rect(ink, 0, 0, width, height);
    text("COLD CIRCUIT / SCENE LOAD FAILED", 10, 10, orange);
    if (const auto *error = game.last_error()) {
      const std::string_view reason(error->message);
      for (size_t i = 0; i < reason.size(); i += 48) text(reason.substr(i, 48), 10, 34 + int(i / 48) * 11);
    }
    text("HOME / 1   RETRY", 10, 88, cyan);
    return;
  }
  sdk::Transform3D pose;
  sdk::Camera3DValue camera;
  sdk::Error3D error = sdk::Error3D::None;
  const bool reprojected = game.sample_render_transform(run.camera, time, pose)
    && sdk::to_camera3d_value(pose, component<sdk::Camera3D>(run.camera), camera) == nullptr
    && frames->render(blit::screen, camera, {}, error);
  if (reprojected || view->render_or_report(blit::screen)) draw_hud();
  if (note && time < note_until) {
    rect(ink, 10, 180, 126, 14);
    text(note, 17, 183, cyan);
  }
}
