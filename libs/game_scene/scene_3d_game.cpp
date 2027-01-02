#include "scene_3d_game.hpp"
#include "project_assets.hpp"
#include "render_settings.hpp"
#ifdef BLIT_DEV_BRIDGE
#include "actions.hpp"
#include "bridge.hpp"
#include <cmath>
#include <cstdio>
#include <cstring>
#endif

#include <cstdio>
#include <utility>

namespace sdk {
  GameScene3D::GameScene3D(GameScene &game, std::shared_ptr<Scene3DSession> session)
    : game_(game), transforms_(game.world, game.world.capacity()), meshes_(game.world, game.world.capacity()),
      cameras_(game.world, game.world.capacity()), lights_(game.world, game.world.capacity()),
      motions_(game.world, game.world.capacity()), parents_(game.world, game.world.capacity()),
      sprites_(game.world, game.world.capacity()), ui_panels_(game.world, game.world.capacity()),
      particle_emitters_(game.world, game.world.capacity()), effects_(game.world, game.world.capacity()),
      decals_(game.world, game.world.capacity()), uv_scrolls_(game.world, game.world.capacity()),
      post_effects_(game.world, game.world.capacity()), skies_(game.world, game.world.capacity()),
      fogs_(game.world, game.world.capacity()), weathers_(game.world, game.world.capacity()),
      light_beams_(game.world, game.world.capacity()), waters_(game.world, game.world.capacity()),
      audio_emitters_(game.world, game.world.capacity()), audio_zones_(game.world, game.world.capacity()),
      zones_(game.world, game.world.capacity()), portals_(game.world, game.world.capacity()), zone_members_(game.world, game.world.capacity()),
      rigid_bodies_(game.world, game.world.capacity()), colliders_(game.world, game.world.capacity()),
      velocities_(game.world, game.world.capacity()), joints_(game.world, game.world.capacity()),
      ropes_(game.world, game.world.capacity()), buoyancy_zones_(game.world, game.world.capacity()),
      controllers_(game.world, game.world.capacity()), triggers_(game.world, game.world.capacity()),
      camera_rigs_(game.world, game.world.capacity()), animators_(game.world, game.world.capacity()),
      ragdolls_(game.world, game.world.capacity()), round_shadows_(game.world, game.world.capacity()), lods_(game.world, game.world.capacity()), scene_(std::move(session)) {
    game_.set_load_hooks({this, prepare, finish, preload, retain, prepare_restore, true, update_hook, pause_hook, opened, opening});
    scene_.set_render_transform_sampler({&game_, render_time, sample_transform, interpolation_enabled});
#ifdef BLIT_DEV_BRIDGE
    bridge_console(this, console);
#endif
  }
  GameScene3D::~GameScene3D() {
#ifdef BLIT_DEV_BRIDGE
    bridge_console(this, nullptr);
#endif
    game_.set_load_hooks({});
    game_.set_seam_hooks({});
  }

#ifdef BLIT_DEV_BRIDGE
  // hit ENTITY px py pz dx dy dz STRENGTH: drop a character with a push at a point. Point and direction are in
  // the entity's own space, so the hit lands on the same place however the character stands.
  bool GameScene3D::console(void *context, const char *line, Result &result) {
    if(std::strncmp(line, "hit ", 4) != 0) return false;
    auto &self = *static_cast<GameScene3D *>(context);
    const auto refuse = [&](const char *format, const char *name = "") {
      result = {false, {}};
      std::snprintf(result.message, sizeof(result.message), format, name);
      return true;
    };
    char name[string_field_size];
    const size_t length = std::strcspn(line += 4, " ");
    if(length >= sizeof(name)) return refuse("entity name too long");
    std::memcpy(name, line, length);
    name[length] = 0;
    Vec3D point, direction;
    float strength;
    char extra;
    if(std::sscanf(line + length, "%f %f %f %f %f %f %f %c", &point.x, &point.y, &point.z,
                   &direction.x, &direction.y, &direction.z, &strength, &extra) != 7)
      return refuse("expected hit entity point direction strength");
    for(const float value : {point.x, point.y, point.z, direction.x, direction.y, direction.z, strength})
      if(!std::isfinite(value)) return refuse("expected finite numbers for the hit");
    if(!vec3d_normalize(direction)) return refuse("the direction of the hit must not be zero");
    auto &world = self.game_.world;
    const auto entity = world.find(name);
    if(!entity) return refuse("no entity '%.40s'", name);
    if(!world.get<Animator3D>(entity)) return refuse("'%.30s' has no Animator3D", name);
    const auto *scenes = self.game_.scene_runtime();
    Affine3D place;
    bool placed = false;
    for(size_t i = 0; scenes && !placed && i < scenes->object_binding_count(); ++i) {
      const auto bound = scenes->object_binding(i);
      placed = bound && bound.index() == entity.index() && self.scene_.world_transform(uint32_t(i), place);
    }
    if(!placed) return refuse("'%.30s' is not placed in this scene", name);
    Ragdoll3DHit hit;
    hit.impulse_point = affine3d_point(place, point);
    hit.impulse = affine3d_vector(place, direction);
    // Scale must not change the strength. An entity's transform always has an inverse, so this stays a direction.
    vec3d_normalize(hit.impulse);
    hit.impulse = {hit.impulse.x * strength, hit.impulse.y * strength, hit.impulse.z * strength};
    // A second hit starts from the clip again.
    self.scene_.stop_ragdoll(entity);
    if(!self.scene_.start_ragdoll(entity, hit)) return refuse("'%.18s' has no free body or a broken skeleton", name);
    result = {true, {}};
    return true;
  }
#endif

  void GameScene3D::attach(Reprojection3D *reprojection) noexcept {
    attached_ = reprojection != nullptr;
    set_seams(attached_ ? reprojection : frames_.get());
  }
  void GameScene3D::set_seams(Reprojection3D *reprojection) noexcept {
    game_.set_seam_hooks(reprojection ? GameScene::SeamHooks{reprojection, seam_approaching, seam_crossed}
                                      : GameScene::SeamHooks{});
  }
  void GameScene3D::seam_approaching(void *context, uint32_t ms) noexcept {
    static_cast<Reprojection3D *>(context)->scene_change_in(ms);
  }
  void GameScene3D::seam_crossed(void *context) noexcept {
    static_cast<Reprojection3D *>(context)->bridge_next_scene_change();
  }

  uint32_t GameScene3D::render_time(const void *) noexcept { return blit::now(); }
  bool GameScene3D::sample_transform(const void *context,Entity entity,uint32_t time,Transform3D &output) noexcept {
    return static_cast<const GameScene *>(context)->sample_render_transform(entity,time,output);
  }
  bool GameScene3D::interpolation_enabled(const void *context) noexcept {
    return static_cast<const GameScene *>(context)->motion_interpolation();
  }

  void GameScene3D::update(uint32_t interval_start) {
    (void)interval_start;
    scene_.update(blit::now());
    if(!effect_sounds_.empty()) scene_.take_effect_sounds(this, [](void *context, const std::string &audio, const std::string &cue) {
      const auto &sounds = static_cast<GameScene3D *>(context)->effect_sounds_;
      const auto found = sounds.find(audio);
      if(found != sounds.end()) found->second->play(cue);
    });
    const char *problem = scene_.ragdoll_problem();
    if(problem == reported_ragdoll_problem_) return;
    reported_ragdoll_problem_ = problem;
    if(problem) blit::log(blit::LogLevel::Warning, "%s", problem);
  }

  void GameScene3D::update_hook(void *context, uint32_t time) { static_cast<GameScene3D *>(context)->update(time); }

  void GameScene3D::pause_hook(void *context, uint32_t now) noexcept { static_cast<GameScene3D *>(context)->reset_clock(now); }

  void GameScene3D::opened(void *context, const RenderSettings &settings) noexcept {
    static_cast<GameScene3D *>(context)->set_frame_mode(settings.frame_mode);
  }

  // The renderer starts with the first scene and keeps its mipmaps, so a later open changes nothing.
  void GameScene3D::opening(void *context, const RenderSettings &settings) noexcept {
    auto &self = *static_cast<GameScene3D *>(context);
    self.scene_.set_mipmaps(settings.mipmaps.value_or(self.code_mipmaps_));
  }

  // Sprites drawn after a warp are unlit cutouts without a tint, so only those keep their look there.
  bool GameScene3D::plain_sprite(const void *context, Entity entity) noexcept {
    const auto *sprite = static_cast<const GameScene *>(context)->world.get<Sprite3D>(entity);
    return sprite && !sprite->lit && sprite->blend == BillboardBlend3D::Cutout &&
           sprite->r == 255 && sprite->g == 255 && sprite->b == 255 && sprite->opacity == 255;
  }

  bool GameScene3D::render_frame(blit::Surface &surface, Error3D &error) {
    if(attached_) return scene_.render(surface, error);
    if(!frames_) {
      if(frame_mode_ == ReprojectionMode3D::Off || !Reprojection3D::available()) return scene_.render(surface, error);
      frames_ = std::make_unique<Reprojection3D>(scene_);
      set_seams(frames_.get());
    }
    if(frames_->mode() != frame_mode_) frames_->set_mode(frame_mode_);
    Camera3DValue camera;
    if(scene_.active_camera(camera) && frames_->render(surface, camera, {&game_, plain_sprite}, error)) return true;
    // Ropes cannot be drawn by the render thread. This also reports a missing camera as it always was.
    return scene_.render(surface, error);
  }

  bool GameScene3D::render_or_report(blit::Surface &surface, blit::Point text_at) {
    // A 2D scene of a 3D game looks as it does in a 2D game, without the 3D background colour.
    if(game_.project_assets() && !scene_.has_3d_entities()) return true;
    Error3D error = Error3D::None;
    if(render_frame(surface, error)) {
      reported_render_error_ = Error3D::None;
      return true;
    }
    if(error != reported_render_error_) {
      blit::log(blit::LogLevel::Error, "3D render: %s", error_text(error));
      reported_render_error_ = error;
    }
    const blit::Pen previous = surface.pen;
    surface.pen = blit::Pen(255, 178, 127);
    surface.text(error_text(error), blit::minimal_font, text_at);
    surface.pen = previous;
    return false;
  }

  Ui3DAction GameScene3D::pointer(const blit::PointerState &state) {
    Error3D error = Error3D::None;
    Ui3DAction action;
    if(!state.active) {
      action = scene_.pointer(-1, -1, false, error);
    } else {
      // A press and release inside one update still reaches the panel as a click.
      if(state.pressed && state.released && !state.down) scene_.pointer(state.position.x, state.position.y, true, error);
      if(error == Error3D::None) action = scene_.pointer(state.position.x, state.position.y, state.down, error);
    }
    if(error != reported_pointer_error_ && error != Error3D::None)
      blit::log(blit::LogLevel::Error, "3D pointer: %s", error_text(error));
    reported_pointer_error_ = error;
    return action;
  }

  bool GameScene3D::prepare_effect_sounds(const std::shared_ptr<ProjectAssets> &assets, SceneError &error) {
    staged_effect_sounds_.clear();
    for(auto &path : scene_.effect_audio()) {
      auto sounds = std::make_shared<AudioCues>();
      if(!sounds->load(path, assets)) {
        error = {};
        std::snprintf(error.file, sizeof(error.file), "%s", path.c_str());
        std::snprintf(error.message, sizeof(error.message), "%s", sounds->last_error().c_str());
        return false;
      }
      staged_effect_sounds_.emplace(std::move(path), std::move(sounds));
    }
    return true;
  }
  bool GameScene3D::prepare(void *context, const SceneDocument &document,
                            std::shared_ptr<ProjectAssets> assets, SceneError &error,
                            std::shared_ptr<const void> retained) {
    auto &game = *static_cast<GameScene3D *>(context);
    return game.scene_.prepare(document, assets, error, true, nullptr, std::move(retained)) && game.prepare_effect_sounds(assets, error);
  }
  bool GameScene3D::prepare_restore(void *context, const SceneDocument &snapshot, const SceneDocument &catalogue,
                                    std::shared_ptr<ProjectAssets> assets, SceneError &error) {
    auto &game = *static_cast<GameScene3D *>(context);
    return game.scene_.prepare(snapshot, assets, error, true, &catalogue) && game.prepare_effect_sounds(assets, error);
  }
  void GameScene3D::finish(void *context, bool success, const SceneRuntime *runtime) noexcept {
    auto &game = *static_cast<GameScene3D *>(context);
    game.scene_.finish(success, runtime);
    if(success) game.effect_sounds_.swap(game.staged_effect_sounds_);
    game.staged_effect_sounds_.clear();
    if(!success) return;
    game.scene_.reset_clock(blit::now());
    game.reported_render_error_ = Error3D::None;
    game.reported_pointer_error_ = Error3D::None;
  }
  bool GameScene3D::preload(void *context, const SceneDocument &document,
                            std::shared_ptr<ProjectAssets> assets, SceneError &error,
                            std::shared_ptr<const void> &retained, size_t &bytes) {
    auto &game = *static_cast<GameScene3D *>(context);
    // Exercise the same full upload/preflight as load without publishing a World.
    // Only immutable CPU resources survive the temporary prepared renderer view.
    Scene3D preflight(game.scene_.session());
    if(!preflight.prepare(document, std::move(assets), error)) return false;
    retained = preflight.retained_resources();
    bytes = preflight.retained_resource_bytes();
    preflight.finish(false);
    return true;
  }
  void GameScene3D::retain(void *context, std::shared_ptr<const void> &retained, size_t &bytes) noexcept {
    const auto &scene = static_cast<GameScene3D *>(context)->scene_;
    retained = scene.retained_resources();
    bytes = scene.retained_resource_bytes();
  }
}
