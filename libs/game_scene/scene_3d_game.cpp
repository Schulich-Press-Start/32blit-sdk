#include "scene_3d_game.hpp"
#include "project_assets.hpp"

#include <utility>

namespace sdk {
  GameScene3D::GameScene3D(GameScene &game, std::shared_ptr<Scene3DSession> session)
    : game_(game), transforms_(game.world, game.world.capacity()), meshes_(game.world, game.world.capacity()),
      cameras_(game.world, game.world.capacity()), lights_(game.world, game.world.capacity()),
      motions_(game.world, game.world.capacity()), parents_(game.world, game.world.capacity()),
      sprites_(game.world, game.world.capacity()), ui_panels_(game.world, game.world.capacity()),
      rigid_bodies_(game.world, game.world.capacity()), colliders_(game.world, game.world.capacity()),
      velocities_(game.world, game.world.capacity()), joints_(game.world, game.world.capacity()),
      ropes_(game.world, game.world.capacity()), buoyancy_zones_(game.world, game.world.capacity()),
      scene_(std::move(session)) {
    game_.set_load_hooks({this, prepare, finish, preload, retain, prepare_restore, true});
    scene_.set_render_transform_sampler({&game_, render_time, sample_transform, interpolation_enabled});
  }
  GameScene3D::~GameScene3D() { game_.set_load_hooks({}); }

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
  }

  Ui3DAction GameScene3D::pointer(const blit::PointerState &state, Error3D &error) {
    if(!state.active) return scene_.pointer(-1, -1, false, error);
    if(state.pressed && state.released && !state.down) {
      scene_.pointer(state.position.x, state.position.y, true, error);
      if(error != Error3D::None) return {};
    }
    return scene_.pointer(state.position.x, state.position.y, state.down, error);
  }

  bool GameScene3D::prepare(void *context, const SceneDocument &document,
                            std::shared_ptr<ProjectAssets> assets, SceneError &error,
                            std::shared_ptr<const void> retained) {
    return static_cast<GameScene3D *>(context)->scene_.prepare(document, std::move(assets), error, true, nullptr,
                                                               std::move(retained));
  }
  bool GameScene3D::prepare_restore(void *context, const SceneDocument &snapshot, const SceneDocument &catalogue,
                                    std::shared_ptr<ProjectAssets> assets, SceneError &error) {
    return static_cast<GameScene3D *>(context)->scene_.prepare(snapshot, std::move(assets), error, true, &catalogue);
  }
  void GameScene3D::finish(void *context, bool success, const SceneRuntime *runtime) noexcept {
    auto &scene = static_cast<GameScene3D *>(context)->scene_;
    scene.finish(success, runtime);
    if(success) scene.reset_clock(blit::now());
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
