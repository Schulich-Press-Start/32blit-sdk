#pragma once

#include "audio_cues.hpp"
#include "game_scene.hpp"
#include "reprojection_3d.hpp"
#include "scene_3d.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"

#include <map>
#include <memory>
#include <string>

namespace sdk {
#ifdef BLIT_DEV_BRIDGE
  struct Result;
#endif
  /// @brief Opt-in native component pools and GameScene transaction attachment.
  /// Construct during init after registrars, before open; GameScene must outlive this object.
  class GameScene3D {
  public:
    /// @brief Attach the 3D pools and load hooks to a GameScene.
    /// @param game The scene to extend; must outlive this object.
    /// @param session Renderer shared with other views, or empty for a private one. A mipmaps setting in
    /// blit-project.json wins over the session's Config3D::mipmaps; without one the session's value stays.
    explicit GameScene3D(GameScene &game, std::shared_ptr<Scene3DSession> session = {});
    /// @brief Detach the load hooks from the GameScene and release the 3D pools and view.
    ~GameScene3D();
    GameScene3D(const GameScene3D &) = delete;
    GameScene3D &operator=(const GameScene3D &) = delete;
    /// @brief The 3D view of the current scene.
    /// @return The view; lives as long as this object.
    Scene3D &scene() noexcept { return scene_; }
    /// @brief The 3D view of the current scene.
    /// @return The view; lives as long as this object.
    const Scene3D &scene() const noexcept { return scene_; }
    /// @brief Draw the current published poses. Rendering never advances the simulation.
    /// @param surface Target, normally blit::screen after set_screen_mode_3d().
    /// @param error Receives the reason on failure.
    /// @return True if the scene was drawn.
    bool render(blit::Surface &surface, Error3D &error) { return scene_.render(surface, error); }
    /// @brief Choose how render_or_report() produces frames, at any time. A successful GameScene::open() sets the
    /// project's frame_mode first, so call this from on_loaded or later to override it.
    ///
    /// Always and Adaptive draw each Sprite3D that is unlit, untinted and Cutout (the defaults) at its current pose in
    /// every frame; everything else moves at the render rate. A scene that a render thread cannot draw, such as one
    /// with Rope3D, and a build without threads draw directly in every mode. A game that attached its own
    /// Reprojection3D chooses the mode there instead.
    /// @param mode The new mode; Off uses no thread and no extra memory.
    void set_frame_mode(ReprojectionMode3D mode) noexcept { frame_mode_ = mode; }
    /// @brief The mode render_or_report() was asked to use.
    /// @return The mode.
    ReprojectionMode3D frame_mode() const noexcept { return frame_mode_; }
    /// @brief Draw the scene in the current frame_mode(); on failure log the error once per change and draw its
    /// text instead. In a loaded 2D scene it draws nothing, so what the game cleared the screen with stays.
    /// @param surface Target, normally blit::screen after set_screen_mode_3d().
    /// @param text_at Top-left of the error text.
    /// @return True if the scene was drawn.
    bool render_or_report(blit::Surface &surface, blit::Point text_at = blit::Point(8, 40));
    /// @brief Advance motion, sprite playback and physics. GameScene::update() calls this for you.
    /// @param interval_start The SDK update time; the pause-aware endpoint is taken from now().
    void update(uint32_t interval_start);
    /// @brief Hold the 3D simulation clock (motion, sprites, physics) and restart render interpolation,
    /// for example while paused. GameScene::update() calls this for you.
    /// @param simulation_time The current blit::now().
    void reset_clock(uint32_t simulation_time) noexcept { scene_.reset_clock(simulation_time); game_.reset_render_interpolation(); }
    /// @brief Send the pointer to world-space UI panels. An error is logged once per change.
    /// @param state Normally blit::pointer.
    /// @return The activated panel button, if any.
    Ui3DAction pointer(const blit::PointerState &state);
    /// @brief Send map seams to a reprojection: each update of a GridWalker step into a connected
    /// map calls its scene_change_in(), and each GameScene::cross_map() its
    /// bridge_next_scene_change(). Doors (travel) call neither.
    /// @param reprojection The reprojection of scene(); it must outlive the attachment. Null detaches.
    void attach(Reprojection3D *reprojection) noexcept;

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
    ComponentPool<ParticleEmitter3D> particle_emitters_;
    ComponentPool<Vfx3D> effects_;
    ComponentPool<Decal3D> decals_;
    ComponentPool<UvScroll3D> uv_scrolls_;
    ComponentPool<PostFx3D> post_effects_;
    ComponentPool<Sky3D> skies_;
    ComponentPool<Fog3D> fogs_;
    ComponentPool<Weather3D> weathers_;
    ComponentPool<LightBeam3D> light_beams_;
    ComponentPool<Water3D> waters_;
    ComponentPool<AudioEmitter3D> audio_emitters_;
    ComponentPool<AudioZone3D> audio_zones_;
    ComponentPool<Zone3D> zones_;
    ComponentPool<Portal3D> portals_;
    ComponentPool<ZoneMember3D> zone_members_;
    ComponentPool<RigidBody3D> rigid_bodies_;
    ComponentPool<Collider3D> colliders_;
    ComponentPool<Velocity3D> velocities_;
    ComponentPool<Joint3D> joints_;
    ComponentPool<Rope3D> ropes_;
    ComponentPool<BuoyancyZone3D> buoyancy_zones_;
    ComponentPool<CharacterController3D> controllers_;
    ComponentPool<TriggerVolume3D> triggers_;
    ComponentPool<CameraRig3D> camera_rigs_;
    ComponentPool<Animator3D> animators_;
    ComponentPool<Ragdoll3D> ragdolls_;
    ComponentPool<RoundShadow3D> round_shadows_;
    ComponentPool<Lod3D> lods_;
    Scene3D scene_;
    ReprojectionMode3D frame_mode_ = ReprojectionMode3D::Off;
    // What the game's code chose, for a project without the setting.
    const bool code_mipmaps_ = scene_.config().renderer.mipmaps;
    // Created by the first frame that needs it; after scene_, so that it is destroyed first.
    std::unique_ptr<Reprojection3D> frames_;
    // The game draws through its own Reprojection3D.
    bool attached_ = false;
    // The sounds of the scene's effects by their .audio.json path. The staged ones wait for finish().
    using EffectSounds = std::map<std::string, std::shared_ptr<AudioCues>, std::less<>>;
    EffectSounds effect_sounds_, staged_effect_sounds_;
    // The last error logged by render_or_report() and pointer(), so a repeating error logs once.
    Error3D reported_render_error_ = Error3D::None;
    Error3D reported_pointer_error_ = Error3D::None;
    // The last Scene3D::ragdoll_problem() logged by update(), so a waiting character logs once.
    const char *reported_ragdoll_problem_ = nullptr;
    bool render_frame(blit::Surface &surface, Error3D &error);
    void set_seams(Reprojection3D *reprojection) noexcept;
    static void opened(void *context, const RenderSettings &settings) noexcept;
    static void opening(void *context, const RenderSettings &settings) noexcept;
    static bool plain_sprite(const void *context, Entity entity) noexcept;
    bool prepare_effect_sounds(const std::shared_ptr<ProjectAssets> &, SceneError &);
    static bool prepare(void *, const SceneDocument &, std::shared_ptr<ProjectAssets>, SceneError &,
                        std::shared_ptr<const void> retained);
    static bool prepare_restore(void *, const SceneDocument &, const SceneDocument &,
                                std::shared_ptr<ProjectAssets>, SceneError &);
    static void finish(void *, bool, const SceneRuntime *) noexcept;
    static bool preload(void *, const SceneDocument &, std::shared_ptr<ProjectAssets>, SceneError &,
                        std::shared_ptr<const void> &, size_t &);
    static void retain(void *, std::shared_ptr<const void> &, size_t &) noexcept;
    static void update_hook(void *context, uint32_t time);
    static void pause_hook(void *context, uint32_t now) noexcept;
    static uint32_t render_time(const void *) noexcept;
    static bool sample_transform(const void *, Entity, uint32_t, Transform3D &) noexcept;
    static bool interpolation_enabled(const void *) noexcept;
    static void seam_approaching(void *context, uint32_t ms) noexcept;
    static void seam_crossed(void *context) noexcept;
#ifdef BLIT_DEV_BRIDGE
    static bool console(void *context, const char *line, Result &result);
#endif
  };
}
