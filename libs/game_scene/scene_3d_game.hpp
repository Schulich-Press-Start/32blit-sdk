#pragma once

#include "game_scene.hpp"
#include "scene_3d.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"

namespace sdk {
  /// Opt-in native component pools and GameScene transaction attachment.
  /// Construct during init after registrars, before open; GameScene must outlive this object.
  class GameScene3D {
  public:
    explicit GameScene3D(GameScene &, std::shared_ptr<Scene3DSession> session = {});
    ~GameScene3D();
    GameScene3D(const GameScene3D &) = delete;
    GameScene3D &operator=(const GameScene3D &) = delete;
    Scene3D &scene() noexcept { return scene_; }
    const Scene3D &scene() const noexcept { return scene_; }
    bool render(blit::Surface &surface, Error3D &error) { return scene_.render(surface, error); }
    // SDK Update supplies an interval start; use the pause-aware endpoint from now().
    void update(uint32_t interval_start);
    void reset_clock(uint32_t simulation_time) noexcept { scene_.reset_clock(simulation_time); game_.reset_render_interpolation(); }
    Ui3DAction pointer(const blit::PointerState &, Error3D &);

  private:
    GameScene &game_;
    ComponentPool<Transform3D> transforms_;
    ComponentPool<MeshRenderer3D> meshes_;
    ComponentPool<Camera3D> cameras_;
    ComponentPool<Light3D> lights_;
    ComponentPool<Motion3D> motions_;
    ComponentPool<Parent3D> parents_;
    ComponentPool<Sprite3D> sprites_;
    ComponentPool<Ui3D> ui_panels_;
    ComponentPool<RigidBody3D> rigid_bodies_;
    ComponentPool<Collider3D> colliders_;
    ComponentPool<Velocity3D> velocities_;
    ComponentPool<Joint3D> joints_;
    ComponentPool<Rope3D> ropes_;
    ComponentPool<BuoyancyZone3D> buoyancy_zones_;
    Scene3D scene_;
    static bool prepare(void *, const SceneDocument &, std::shared_ptr<ProjectAssets>, SceneError &,
                        std::shared_ptr<const void> retained);
    static bool prepare_restore(void *, const SceneDocument &, const SceneDocument &,
                                std::shared_ptr<ProjectAssets>, SceneError &);
    static void finish(void *, bool, const SceneRuntime *) noexcept;
    static bool preload(void *, const SceneDocument &, std::shared_ptr<ProjectAssets>, SceneError &,
                        std::shared_ptr<const void> &, size_t &);
    static void retain(void *, std::shared_ptr<const void> &, size_t &) noexcept;
    static uint32_t render_time(const void *) noexcept;
    static bool sample_transform(const void *, Entity, uint32_t, Transform3D &) noexcept;
    static bool interpolation_enabled(const void *) noexcept;
  };
}
