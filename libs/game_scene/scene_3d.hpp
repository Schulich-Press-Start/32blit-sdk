#pragma once

#include "scene.hpp"
#include "three_d_components.hpp"
#include "../three_d/three_d.hpp"
#include "../three_d/environment_3d.hpp"
#include "../three_d/affine_3d.hpp"
#include "../three_d/particle_list_3d.hpp"
#include "../three_d/physics_3d.hpp"
#include "../three_d/ragdoll_3d.hpp"
#include "../three_d/skeleton_3d.hpp"
#include "../three_d/vec3d_math.hpp"

#include <memory>
#include <string_view>
#include <vector>

namespace sdk {
  class ProjectAssets;
  struct Transform3D;
  BLIT3D_VARIANT_BEGIN
  class Scene3DSession;
  BLIT3D_VARIANT_END
  struct ParticlePicture3D;
  struct SkeletonAsset3D;
  struct AnimationAsset3D;

  /// @brief Budgets for a Scene3D and the renderer session it creates.
  struct Scene3DConfig {
    /// @brief Renderer limits: meshes, textures, instances, resource bytes and clear colour.
    /// Shared session limits include every active, staged and retained view.
    Config3D renderer{512, 128, 1024, 16 * 1024 * 1024, {32, 39, 52}};
    /// @brief Most 3D objects one scene may hold.
    uint16_t max_objects = 256;
    /// @brief Most draws (meshes, ropes and billboards) one scene may submit.
    uint16_t max_draws = 512;
    /// @brief Most Animator3D components one scene may prepare. Each one owns a bone palette and a
    /// copy of its mesh's vertex streams, prepared with the scene, so this bounds memory; the
    /// per-frame cost is bounded by max_skinned_vertices instead, because cost follows vertices.
    uint16_t max_animators = 64;
    /// @brief Most skinned vertices one scene may prepare across every Animator3D. This is the
    /// skinning budget: 2,048 vertices cost 1,583 us per drawn frame on a 1 GHz Miyoo Mini Plus, and
    /// the marginal cost above that is 772 ns a vertex (docs/3DPerformance.md). A scene that names more is refused at prepare
    /// rather than shipping a frame that cannot hold it.
    uint16_t max_skinned_vertices = 2048;
    /// @brief Most fixed physics steps one update may run; 25 is 250 ms. Whole excess steps are dropped.
    uint16_t max_catch_up_steps = 25;
    /// @brief Physics world settings.
    PhysicsConfig3D physics{};
    /// @brief Most characters that may be ragdolls at once. Their storage, about 11 KB each, is
    /// reserved with the scene and never exceeds one per Animator3D; 0 reserves nothing.
    uint16_t max_ragdolls = 4;
    /// @brief Most particles all effects of one scene may have alive together: every Vfx3D, counting its
    /// copies, and every ParticleEmitter3D. Each reserves what it can need when the scene loads; a scene that
    /// needs more is refused then. A scene without effects reserves nothing. At most 4096.
    uint16_t max_particles = 512;
    /// @brief Copy horizontal bands of the picture that did not change since the last frame instead
    /// of drawing them again. For scenes with a still camera: menus over 3D, dialogue, fixed views
    /// and pauses. It keeps one more frame of pixels (150 KB at 320x240) and never changes the image;
    /// while the camera moves it saves nothing.
    bool reuse_unchanged_bands = false;
  };

  /// @brief Resource and timing counters, for HUDs and budget tuning.
  struct Scene3DStats {
    /// @brief The shared renderer's counters.
    Stats3D session{};
    /// @brief CPU bytes held by the active scene's prepared assets.
    size_t cpu_resource_bytes = 0;
    /// @brief Draws the active scene holds: every mesh primitive, rope segment and billboard,
    /// including the extra instances a Lod3D keeps ready for its farther levels.
    uint32_t active_draws = 0;
    /// @brief Fixed physics steps run by the last update().
    uint32_t last_update_steps = 0;
    /// @brief Zones the last render() reached; every zone before the first render, 0 when
    /// nothing is zoned.
    uint16_t visible_zones = 0;
    /// @brief Prepared Zone3D components in the active scene; 0 means nothing is zoned.
    uint16_t zone_count = 0;
    /// @brief Skinned vertices rewritten for the newest frame, summed over the visible characters
    /// whose clip moved. update() only moves clips, and drawing rewrites each mesh once, however many
    /// fixed steps ran in between. Multiply by the measured per-vertex cost to get the skinning time
    /// the frame paid; 0 after an update() nothing was drawn for, or when nothing moved.
    uint32_t skinned_vertices = 0;
    /// @brief TriggerVolume3D enter/exit events the last update() produced, summed over its fixed
    /// steps. A level whose triggers nothing enters or leaves reports 0, which is the point of the
    /// overlap bitset: the pass costs the compare of one word per collider, not an event.
    uint32_t trigger_events = 0;
    /// @brief Prepared Collider3D components in the active scene - the colliders a spatial query
    /// walks. This is the count the query and trigger cost scales with.
    uint32_t colliders = 0;
    /// @brief Prepared TriggerVolume3D components in the active scene.
    uint32_t triggers = 0;
    /// @brief Ragdolls the last update() still had to move. One that has come to rest is not counted
    /// and costs nothing.
    uint32_t moving_ragdolls = 0;
    /// @brief See-through triangles of effect meshes in the last rendered frame.
    size_t effect_triangles = 0;
    /// @brief Live particles of every Vfx3D and ParticleEmitter3D. `session` tells how many were drawn.
    uint32_t particles = 0;
    /// @brief Particles that were not born because an emitter's pool was full, since each emitter last
    /// started. Anything but 0 means an effect is played faster, or turned up further, than the room
    /// reserved for it when the scene loaded.
    uint32_t dropped_particles = 0;
    /// @brief Simulation time skipped because updates exceeded max_catch_up_steps, in milliseconds.
    uint64_t dropped_simulation_ms = 0;
    /// @brief The renderer lost resources and the scene must be prepared again.
    bool refresh_required = false;
  };

  /// @brief Which flat surface of an object billboard_corners describes.
  enum class SceneBillboardKind3D : uint8_t { Sprite, Ui, Decal, Beam, Water };
  /// @brief The nearest object under a screen point, from Scene3D::pick.
  struct ScenePick3D {
    /// @brief The entity hit (invalid in authoring views).
    Entity entity{};
    /// @brief Index of the hit object in the scene document.
    uint32_t document_index=scene_end;
    /// @brief Distance from the camera along the ray, in world units.
    float distance=0;
    /// @brief World-space hit point.
    Vec3D point{};
    /// @brief Horizontal texture coordinate at the hit, 0 to 1; see v.
    float u=0, v=0;
    /// @brief true when a Ui3D panel was hit rather than geometry.
    bool ui=false;
  };
  /** @var ScenePick3D::v
      @brief Vertical texture coordinate at the hit, 0 to 1. */
  /// @brief One Zone3D box or Portal3D opening of the current view, as the visibility pass placed it.
  /// Authoring tools draw these to show what the pass can see; games rarely need them, because
  /// zone_visible() already answers the question for one entity.
  struct ZoneDebug3D {
    /// @brief True for a Zone3D room box, false for a Portal3D opening.
    bool zone = true;
    /// @brief Index of the component's object in the scene document, so a tool can match it to an entity.
    uint32_t document_index = scene_end;
    /// @brief Low corner of the world-space box. A Portal3D box is its opening, taken through the
    /// entity's pose and one unit deep, which is the box the pass tests against the view volume.
    Vec3D low{};
    /// @brief High corner of the same box, as the pass tested it.
    Vec3D high{};
    /// @brief A zone: whether this camera's pass submits its contents. A portal: whether it is open.
    bool active = true;
  };
  /// @brief Where a spatial query stopped, and what it stopped on.
  struct SceneQueryHit3D {
    /// @brief The entity the query hit; invalid in an authoring view.
    Entity entity{};
    /// @brief Index of the hit object in the scene document.
    uint32_t document_index=scene_end;
    /// @brief Distance from the query origin along its direction, in world units.
    float distance=0;
    /// @brief World-space contact point.
    Vec3D point{};
    /// @brief Surface normal at the contact, pointing back towards the query origin.
    Vec3D normal{};
    /// @brief The collider's `Collider3D::category`, so a caller can branch on what it hit
    /// without a second lookup.
    uint32_t category=0;
  };
  /// @brief What a character controller wants moved this step.
  struct CharacterMove3D {
    /// @brief Desired horizontal velocity in world units per second; y is ignored when
    /// apply_gravity is true, because the scene owns the fall.
    Vec3D velocity{};
    /// @brief Upward speed to apply before gravity, in world units per second; 0 for no jump.
    float jump_speed=0;
    /// @brief Let CharacterController3D::gravity drive the vertical velocity for this step.
    bool apply_gravity=true;
  };
  /// @brief The step a character controller actually took, after collision.
  struct CharacterStep3D {
    /// @brief World position of the capsule base after the move; the entity's Transform3D holds it.
    Vec3D position{};
    /// @brief The velocity that actually moved the character. A wall clips a component to 0.
    Vec3D velocity{};
    /// @brief Up-facing normal of the surface the character stands on; (0,1,0) on flat ground.
    Vec3D ground_normal{0,1,0};
    /// @brief The character rests on something.
    bool grounded=false;
    /// @brief The move climbed a step within CharacterController3D::step_height.
    bool stepped_up=false;
    /// @brief How many colliders clipped the move; 0 for a clean move.
    uint8_t blocked_by=0;
  };
  /// @brief One TriggerVolume3D overlap change from the last fixed step.
  struct TriggerEvent3D {
    /// @brief The TriggerVolume3D's entity.
    Entity trigger{};
    /// @brief The other entity, whose Collider3D entered or left the volume. A recycled or
    /// destroyed handle is possible on Exit, so recheck it with World::alive before using it.
    Entity other{};
    /// @brief true when the overlap began, false when it ended. A volume that keeps overlapping
    /// an entity reports nothing until it changes, which is what makes the pass free.
    bool entered=true;
  };
  /// @brief One play of an effect file, from Scene3D::play_effect(). It stays harmless after the play has ended.
  struct EffectPlay3D {
    /// @brief Number of the play; 0 for none.
    uint32_t id = 0;
    /// @brief true when the effect was started.
    explicit operator bool() const noexcept { return id != 0; }
  };
  /// @brief What a character's clips are doing, from Scene3D::animation_state().
  struct AnimationState3D {
    /// @brief Animator3D::clip.
    ClipState3D body{};
    /// @brief Animator3D::upper_clip.
    ClipState3D upper{};
  };
  /// @brief An Animator3D character of a scene that is not running, from Scene3D::preview_rig(). Everything
  /// belongs to the scene and is valid until its next finish().
  struct PreviewRig3D {
    /// @brief Poses the character. The next render() shows what it plays.
    SkeletonPlayer3D *player = nullptr;
    /// @brief The bones the player uses, in skeleton slot order.
    const SkeletonBone3D *bones = nullptr;
    /// @brief Entries in `bones`.
    size_t bone_count = 0;
    /// @brief The same bones with their names.
    const SkeletonAsset3D *skeleton = nullptr;
    /// @brief The clips the character can play.
    const AnimationAsset3D *animations = nullptr;
    /// @brief The component as the scene has it.
    const Animator3D *animator = nullptr;
  };
  /// @brief What Scene3D::ragdoll_state reports about a character.
  enum class RagdollState3D : uint8_t {
    /// @brief Animator3D's clip poses the character.
    None,
    /// @brief The body is falling or settling.
    Moving,
    /// @brief The body lies still. It keeps its pose and costs nothing.
    Resting
  };
  /// @brief Combine authored tuning with a hit from code, to change a value for one fall.
  /// @param tuning How the body falls, normally an entity's own component.
  /// @param hit What pushes it.
  /// @return Settings for Scene3D::start_ragdoll.
  inline Ragdoll3DSettings ragdoll_settings(const Ragdoll3D &tuning, const Ragdoll3DHit &hit = {}) noexcept {
    Ragdoll3DSettings settings;
    static_cast<Ragdoll3DHit &>(settings) = hit;
    settings.impulse_radius = tuning.impulse_radius;
    settings.gravity = tuning.gravity;
    settings.damping = tuning.damping;
    settings.friction = tuning.friction;
    settings.radius = tuning.radius;
    settings.rest_speed = tuning.rest_speed;
    settings.max_seconds = tuning.max_seconds;
    settings.collision_mask = tuning.collision_mask;
    return settings;
  }
  /// @brief What a world-space UI panel did with pointer or navigation input.
  struct Ui3DAction {
    /// @brief The panel's entity, or invalid when no panel was involved.
    Entity entity{};
    /// @brief Index of the panel's object in the scene document.
    uint32_t document_index=scene_end;
    /// @brief Activated button ID, or empty; valid until the next load.
    std::string_view id{};
    /// @brief The panel holds the pointer, so the game should ignore it.
    bool captured=false;
  };


  /// @brief Shared local-pose sampling for runtime rendering and picking. Authoring
  /// views stay direct. A null clock passes time zero to the supplied sampler.
  struct SceneTransformSampler3D {
    /// @brief Passed unchanged to every callback.
    const void *context = nullptr;
    /// @brief The render time to sample at.
    uint32_t (*time)(const void *) noexcept = nullptr;
    /// @brief Write an entity's local pose at render_time; false fails the render with InvalidTransform.
    bool (*sample)(const void *, Entity, uint32_t render_time, Transform3D &) noexcept = nullptr;
    /// @brief Whether sampling is on; null means always.
    bool (*enabled)(const void *) noexcept = nullptr;
  };

  /// @brief Camera, lights and environment of one frame: everything the renderer needs besides what it draws.
  struct SceneView3D {
    /// @brief One point light slot.
    struct Point {
      /// @brief World position.
      Vec3D position{};
      /// @brief Light colour.
      Color3D color{};
      /// @brief Reach in world units.
      float range = 1;
      /// @brief Strength; 0 for an unused slot.
      float intensity = 0;
    };
    /// @brief The camera the frame is rendered from.
    Camera3DValue camera{};
    /// @brief Direction of the directional light.
    Vec3D light_direction{0, -1, 0};
    /// @brief Colour of the directional light.
    Color3D light_color{};
    /// @brief Strength of the directional light; 0 without one.
    float light_intensity = 0;
    /// @brief Planar ground shadow settings.
    DirectionalShadow3DValue shadows{};
    /// @brief Ambient level from the directional light (Renderer3D::set_ambient).
    float ambient = default_ambient3d;
    /// @brief The four point light slots.
    Point points[4];
    /// @brief The spot light slots; an unused one has an intensity of 0. The time of day does not change them.
    SpotLight3DValue spots[max_spot_lights3d];
    /// @brief Sky, fog, weather and water.
    Environment3DValue environment{};
    /// @brief The reflection picture to repaint with environment.sky, or empty when nothing mirrors the sky.
    Texture3D sky_reflection{};
    /// @brief A view without lights.
    SceneView3D() noexcept { for(auto &spot : spots) spot.intensity = 0; }
  };

  /// @brief What the effects of one frame draw over its meshes. The vectors keep their capacity. Images and
  /// meshes point into the active scene: use them before the next load.
  struct ParticleFrame3D {
    /// @brief Particles to draw.
    std::vector<Particle3DValue> particles;
    /// @brief See-through pictures to draw.
    std::vector<ParticleImage3DValue> particle_images;
    /// @brief See-through meshes to draw.
    std::vector<ParticleMesh3DValue> particle_meshes;
    /// @brief All of them, for Renderer3D::set_particles().
    /// @return The list, which points into this frame.
    ParticleList3D particle_list() const noexcept {
      return {particles.data(), particles.size(), particle_images.data(), particle_images.size(), particle_meshes.data(), particle_meshes.size()};
    }
    /// @brief Remove everything and keep the memory.
    void clear_particles() noexcept { particles.clear(); particle_images.clear(); particle_meshes.clear(); }
    /// @brief Exchange the contents of two frames.
    /// @param other The other frame.
    void swap_particles(ParticleFrame3D &other) noexcept {
      particles.swap(other.particles);
      particle_images.swap(other.particle_images);
      particle_meshes.swap(other.particle_meshes);
    }
  };

  /// @brief One Scene3D frame split into plain values: Scene3D::record() fills it on the thread
  /// that runs the simulation and Scene3D::execute() renders it, possibly on another thread.
  /// Renderer handles in it stay valid while Scene3D::epoch() equals `epoch`. The vectors keep
  /// their capacity between records, so reserve them once and recording does not allocate.
  struct ScenePacket3D : SceneView3D, ParticleFrame3D {
    /// @brief A mesh instance and the values render() would give it.
    struct Instance {
      /// @brief The renderer instance.
      Instance3D handle{};
      /// @brief true to use `world`, false to use `transform`.
      bool affine = false;
      /// @brief Pose of a root object.
      Transform3DValue transform{};
      /// @brief World matrix of a parented object.
      Affine3D world{};
      /// @brief Whether the instance casts the planar ground shadow.
      bool cast_shadows = false;
      /// @brief Lighting, mapping, sidedness, filter and reflection.
      MeshRenderOptions3D options{};
      /// @brief Unique mesh to shift, or empty when the instance does not scroll.
      Mesh3D scroll_mesh{};
      /// @brief Horizontal texture offset captured for this frame.
      float uv_u = 0;
      /// @brief Vertical texture offset captured for this frame.
      float uv_v = 0;
    };
    /// @brief A billboard and the values render() would give it.
    struct Billboard {
      /// @brief The renderer billboard.
      Billboard3D handle{};
      /// @brief World matrix of the billboard's object.
      Affine3D world{};
      /// @brief Size, pivot, texture rectangle and blending.
      Billboard3DValue value{};
    };
    /// @brief A dynamic sprite billboard left out of the render for the caller to draw at its
    /// current pose. The CPU texture belongs to the active scene: use it before the next load.
    struct Overlay {
      /// @brief World matrix of the sprite's object.
      Affine3D world{};
      /// @brief Size, pivot, texture rectangle and blending.
      Billboard3DValue value{};
      /// @brief RGB565 texels, row stride `width`.
      const uint16_t *pixels = nullptr;
      /// @brief Coverage per texel (0 to 255), or null for opaque.
      const uint8_t *alpha = nullptr;
      /// @brief Texture width in texels.
      uint16_t width = 0;
      /// @brief Texture height in texels.
      uint16_t height = 0;
    };
    /// @brief Scene3D::epoch() when recorded.
    uint64_t epoch = 0;
    /// @brief No active scene or nothing to draw: execute() clears to the background.
    bool empty = true;
    /// @brief Settings to apply to the presented frame, not the reprojection source.
    PostFx3D post_fx{};
    /// @brief Mesh instances to draw.
    std::vector<Instance> instances;
    /// @brief Billboards to draw.
    std::vector<Billboard> billboards;
    /// @brief Dynamic billboards the caller draws itself.
    std::vector<Overlay> overlays;
    /// @brief Round shadows, already placed on the ground.
    std::vector<RoundShadow3DValue> round_shadows;
  };
  /// @brief Chooses the sprite billboards Scene3D::record() returns as overlays instead of drawing.
  struct SceneDynamicFilter3D {
    /// @brief Passed unchanged to `dynamic`.
    const void *context = nullptr;
    /// @brief true for an entity whose sprite is an overlay; null makes none dynamic.
    bool (*dynamic)(const void *context, Entity entity) noexcept = nullptr;
  };
  namespace effects { struct Band; }
  namespace detail {
    BLIT3D_VARIANT_BEGIN
    struct ScreenLayers3D;
    BLIT3D_VARIANT_END
  }
  BLIT3D_VARIANT_BEGIN
  /// @brief No-HAL scene renderer. Shared sessions retain one renderer, while each view
  /// owns its selected instances and published scene independently.
  class Scene3D {
  public:
    /// @brief A view with its own renderer session and default limits.
    Scene3D();
    /// @brief A view with its own renderer session.
    /// @param config Budgets for the session and the view.
    explicit Scene3D(const Scene3DConfig &config);
    /// @brief A view sharing another view's renderer session.
    /// @param session The shared session.
    explicit Scene3D(std::shared_ptr<Scene3DSession> session);
    /// @brief Release this view; a shared renderer session lives on while other views hold it.
    ~Scene3D();
    Scene3D(const Scene3D &) = delete;
    Scene3D &operator=(const Scene3D &) = delete;

    /// @brief The renderer session, for sharing with another view.
    /// @return The session.
    std::shared_ptr<Scene3DSession> session() const noexcept;
    /// @brief The session's budgets.
    /// @return The config the session was created with.
    const Scene3DConfig &config() const noexcept;
    /// @brief Change Config3D::mipmaps of the session before its renderer starts, which the first prepare() does.
    /// @param enabled true to build smaller copies of every texture.
    /// @return false, without a change, when the running renderer was made with the other value.
    bool set_mipmaps(bool enabled) noexcept;
    /// @brief `retained` may be an earlier retained_resources() from the same ProjectAssets
    /// generation: asset names it already resolved are reused without resolving
    /// their paths again, so travel to a preloaded scene is not filesystem-bound.
    /// Other names, and snapshots from another generation, use the normal lookups.
    /// Stages the scene; the live scene is unchanged until finish(true).
    /// @param document The scene or snapshot to stage.
    /// @param assets Asset service for the scene's project.
    /// @param error Receives the reason on failure.
    /// @param require_camera false lets authoring views stage scenes without a camera.
    /// @param catalogue The authored scene behind a snapshot, or null.
    /// @param retained Earlier retained_resources(), or empty.
    /// @return false, with nothing staged, on failure.
    bool prepare(const SceneDocument &document, std::shared_ptr<ProjectAssets> assets, SceneError &error,
                 bool require_camera = true, const SceneDocument *catalogue = nullptr,
                 std::shared_ptr<const void> retained = {});
    /// @brief Publish the staged scene, or drop it.
    /// @param success true to make the staged scene active.
    /// @param runtime The runtime that created the entities, for binding them; null in authoring views.
    void finish(bool success, const SceneRuntime *runtime = nullptr) noexcept;
    /// @brief Draw the active scene. Rendering never advances the simulation.
    /// @param surface The target. Normally the screen, Renderer3D::screen_width() x screen_height(): in a
    /// guard-band build it gets the centre of the larger render frame at the camera's own field of view,
    /// and in a build with an output scale the finished picture is enlarged into it once, so draw the
    /// HUD afterwards. A surface of render_width() x render_height() gets the whole render frame as it is.
    /// @param error Receives the reason on failure.
    /// @param navigation_camera An editor camera to use instead of the scene's, or null. It looks at held things
    /// (MeshRenderer3D::held_in_front) from outside, so walls hide them like anything else.
    /// @return false when nothing could be drawn.
    bool render(blit::Surface &surface, Error3D &error, const Camera3DValue *navigation_camera = nullptr);
    /// @brief Use interpolated poses when rendering and picking.
    /// @param sampler The callbacks; a default-constructed sampler turns sampling off.
    void set_render_transform_sampler(SceneTransformSampler3D sampler) noexcept;
    /// @brief Choose how a build with an output scale of 2 enlarges the picture to the screen, also
    /// through Reprojection3D. Change it at any time, for example from an options menu; the next frame
    /// uses it. Without an output scale it has no effect.
    /// @param filter The filter; Nearest until this is called.
    void set_upscale_filter(UpscaleFilter3D filter) noexcept;
    /// @brief The filter chosen with set_upscale_filter().
    /// @return The filter.
    UpscaleFilter3D upscale_filter() const noexcept;
    /// @brief Authoring-only transform preview; refuses runtime-bound worlds and performs no allocation/IO.
    /// @param document_index Object index in the document.
    /// @param value The pose to show.
    /// @param error Receives the reason on failure.
    /// @return false when the object cannot be previewed.
    bool preview_transform(uint32_t document_index, const Transform3DValue &value, Error3D &error) noexcept;
    /// @brief Authoring-only: reach the animation player of a character, to show it in any pose.
    /// @param document_index Object index in the document.
    /// @param output Receives the character; unchanged on failure.
    /// @return false for an object without a working Animator3D, and in a running game.
    bool preview_rig(uint32_t document_index, PreviewRig3D &output) noexcept;
    /// @brief Resolve prepared/runtime local hierarchy poses without allocation. Output stays unchanged on failure.
    /// Runtime render samplers also apply here; simulation components and physics are never changed.
    /// @param document_index Object index in the document.
    /// @param output Receives the object's world transform.
    /// @return false for an unknown, dead or untransformed object.
    bool world_transform(uint32_t document_index, Affine3D &output) const noexcept;
    /// @brief The world transform of an object's parent; identity for a root object.
    /// @param document_index Object index in the document.
    /// @param output Receives the parent's world transform.
    /// @return false for an unknown, dead or untransformed object.
    bool parent_transform(uint32_t document_index, Affine3D &output) const noexcept;
    /// @brief The active scene's physics world.
    /// @return The world, or nullptr without an active scene or physics bodies.
    Physics3D *physics() noexcept;
    /// @brief The physics body created for an entity.
    /// @param entity A live entity of the active scene.
    /// @return The body handle, or an empty handle when the entity has none.
    PhysicsBody3D physics_body(Entity entity) const noexcept;
    /// @brief Whether the last rendered frame submitted a Zone3D's contents.
    /// The zone graph is traversed from the room the camera stands in, through open Portal3D
    /// components the camera's view volume reaches, so this answers "did the player's view
    /// include this room" without the caller owning any of that bookkeeping. Optional
    /// components on the same zone entity - audio, AI wake-up, physics sleep - read it the
    /// same way. True before any frame has been drawn with zones, for an entity that is not a
    /// Zone3D, and for every zone in a scene that has none.
    /// @param zone An entity with Zone3D in the active scene.
    /// @return Whether the latest visibility pass submitted that zone.
    bool zone_visible(Entity zone) const noexcept;
    /// @brief Start or restart a prepared emitter. It plays alongside other emitters and ordinary audio cues.
    /// @param entity The live entity carrying AudioEmitter3D.
    /// @return False when the scene has no prepared clip for this entity.
    bool play_audio(Entity entity) noexcept;
    /// @brief Stop a prepared emitter without releasing its clip.
    /// @param entity The live entity carrying AudioEmitter3D.
    /// @return False when the scene has no prepared clip for this entity.
    bool stop_audio(Entity entity) noexcept;
    /// @brief Where a world point lands in the image the active scene draws or would draw.
    /// This is the pairing every world-space HUD marker needs: project the entity's head with it,
    /// plot the result with ScreenUi, and the marker sits where the camera sees the head. Nothing
    /// is rendered and nothing is allocated. A point behind the camera has no screen position, so
    /// it returns false rather than mirroring the point across the screen.
    /// @param world The point, in world units.
    /// @param output Receives screen pixels (within Renderer3D::screen_width() x screen_height(), also
    /// with an output scale), forward-axis depth and an on-screen test.
    /// @return false when there is no active scene, no single active camera, or the point is at
    /// or behind the camera.
    bool world_to_screen(Vec3D world, ProjectPoint3D &output) const noexcept;
    /// @brief The camera render() draws with: the scene's one active Camera3D at the current render time.
    /// @param output Receives the camera.
    /// @return false when there is no active scene or no single active camera.
    bool active_camera(Camera3DValue &output) const noexcept;
    /// @brief Whether the active scene places an entity with a 3D component.
    /// @return false for a 2D scene, or without an active scene.
    bool has_3d_entities() const noexcept;
    /// @brief Where a world-space ray first meets a collider, against the prepared scene.
    /// Hitscan, line-of-sight, camera wall push-in and ground probes all ask this, and the answer
    /// comes from the colliders the level already has rather than from the drawn triangles, so it
    /// is cheap and it does not care which LOD is showing.
    /// @param origin Ray start in world units.
    /// @param direction Ray direction; normalised here, so any length works.
    /// @param max_distance Reach in world units, positive.
    /// @param mask Collider categories to test, one bit per Collider3D::category; 0 hits nothing.
    /// @param hit Receives the nearest contact; untouched on a miss.
    /// @param ignore An entity to skip, usually the owner of the ray.
    /// @return false when nothing was hit within max_distance.
    bool raycast_3d(Vec3D origin, Vec3D direction, float max_distance, uint32_t mask,
                    SceneQueryHit3D &hit, Entity ignore = {}) const noexcept;
    /// @brief raycast_3d() for an entity: it tests the categories the entity's Collider3D::mask
    /// selects and skips the entity itself.
    /// @param caster A live entity with Collider3D.
    /// @param origin Ray start in world units.
    /// @param direction Ray direction; any length.
    /// @param max_distance Reach in world units.
    /// @param hit Receives the nearest contact; untouched on a miss.
    /// @return false when nothing was hit or the entity has no collider.
    bool raycast_3d(Entity caster, Vec3D origin, Vec3D direction, float max_distance, SceneQueryHit3D &hit) const noexcept;
    /// @brief Where a swept sphere first meets a collider. Projectiles, character ground probes
    /// and camera collision all need the radius, because they collide with a volume rather than a
    /// line. Box, sphere and capsule Collider3D shapes are tested exactly for their own geometry;
    /// a cylinder tests its bounding cylinder, and a convex collider its world-aligned bounds.
    /// @param origin Sphere centre at the start of the sweep.
    /// @param direction Sweep direction; normalised here. A zero direction is a valid sphere test
    /// of a single position.
    /// @param max_distance Sweep length in world units, at least 0.
    /// @param radius Sphere radius in world units, positive.
    /// @param mask Collider categories to test.
    /// @param hit Receives the nearest contact, with the outward surface normal; untouched on a miss.
    /// @param ignore An entity to skip, usually the mover.
    /// @return false when nothing was hit.
    bool sphere_cast_3d(Vec3D origin, Vec3D direction, float max_distance, float radius, uint32_t mask,
                        SceneQueryHit3D &hit, Entity ignore = {}) const noexcept;
    /// @brief sphere_cast_3d() for an entity: it tests the categories the entity's Collider3D::mask
    /// selects and skips the entity itself.
    /// @param caster A live entity with Collider3D.
    /// @param origin Sphere centre at the start of the sweep.
    /// @param direction Sweep direction; any length.
    /// @param max_distance Sweep length in world units.
    /// @param radius Sphere radius in world units.
    /// @param hit Receives the nearest contact; untouched on a miss.
    /// @return false when nothing was hit or the entity has no collider.
    bool sphere_cast_3d(Entity caster, Vec3D origin, Vec3D direction, float max_distance, float radius,
                        SceneQueryHit3D &hit) const noexcept;
    /// @brief Move a CharacterController3D capsule through the level for one fixed step.
    /// The scene owns the wall resolution so neither slice rolls its own: the capsule is swept
    /// against the colliders its collision_mask selects, steps up to step_height are climbed,
    /// surfaces steeper than max_slope_deg are slid down, and gravity is applied when asked.
    /// It writes the entity's Transform3D position, so the next render() draws the character where
    /// it ended up. Kinematic by design: the controller is driven by the game, not by the solver,
    /// and needs no RigidBody3D.
    /// @param entity A live entity with Transform3D and CharacterController3D.
    /// @param move Desired velocity, jump and gravity for this step.
    /// @param step_seconds Elapsed time in seconds; the engine's fixed step is what update() uses.
    /// @param output Receives the step that was actually taken.
    /// @return false when the entity has no controller, its fields are invalid, or step_seconds is
    /// not a positive finite number.
    bool move_and_slide(Entity entity, const CharacterMove3D &move, float step_seconds,
                        CharacterStep3D &output) noexcept;
    /// @brief Where a character is in its clips: to wait for an attack to finish, or to play a footstep
    /// at the right moment with ClipState3D::passed(). It describes the last update(); a clip named
    /// since then starts in the next one.
    /// @param entity A live entity with Animator3D in the active scene.
    /// @param output Receives the state.
    /// @return false when the entity has no animated skeleton.
    bool animation_state(Entity entity, AnimationState3D &output) const noexcept;
    /// @brief Play the current clip from its beginning again, for a second attack with the same clip.
    /// It fades over Animator3D::fade_seconds. Naming another clip needs no call.
    /// @param entity A live entity with Animator3D in the active scene.
    /// @param part Body for Animator3D::clip, UpperBody for Animator3D::upper_clip.
    /// @return false when that part plays no clip.
    bool restart_animation(Entity entity, AnimationPart3D part = AnimationPart3D::Body) noexcept;
    /// @brief Let an animated character go limp: its body falls from the pose it is in, carries on
    /// with the movement of its clip, and lands on the scene's colliders.
    /// A character that only has to drop needs no call: turn on the `limp` field of its Ragdoll3D.
    /// It takes over from Animator3D::clip until stop_ragdoll() or the next load. The body is
    /// simulated by update() in world space, so moving the entity afterwards does not drag the body
    /// along; `enabled` false freezes it. Call this before changing the clip. Colliders on the
    /// entity itself are ignored, and a body at rest does not wake when a collider moves away.
    /// Nothing is allocated. The entity's Ragdoll3D says how it falls, and the defaults do without
    /// one; only the hit comes from code. A Ragdoll3D's `limp` is turned on with it.
    /// @param entity A live entity with Animator3D in the active scene.
    /// @param hit What pushes the body; the default only lets go.
    /// @return false when the entity has no animated skeleton or is already limp, the hit, tuning or
    /// skeleton is unusable, or Scene3DConfig::max_ragdolls bodies are in use.
    bool start_ragdoll(Entity entity, const Ragdoll3DHit &hit = {}) noexcept;
    /// @brief The same fall with every setting chosen by code; the tuning in a Ragdoll3D is not read.
    /// Use ragdoll_settings() to start from that tuning and change a part of it.
    /// @param entity A live entity with Animator3D in the active scene.
    /// @param settings Push, gravity, friction, collision mask and resting rules.
    /// @return false as for the other form.
    bool start_ragdoll(Entity entity, const Ragdoll3DSettings &settings) noexcept;
    /// @brief Give a character back to its Animator3D. The clip carries on from where it stood.
    /// A Ragdoll3D's `limp` is turned off with it, also while the character still waits to fall.
    /// @param entity An entity start_ragdoll() succeeded for.
    /// @return false when the entity is not a ragdoll.
    bool stop_ragdoll(Entity entity) noexcept;
    /// @brief Whether a character is limp, and whether it has stopped moving.
    /// @param entity The entity to ask about.
    /// @return None for an entity that is not a ragdoll.
    RagdollState3D ragdoll_state(Entity entity) const noexcept;
    /// @brief Why a character whose Ragdoll3D::limp is on is still standing after the last update().
    /// One that only lacks a free body keeps animating and falls once another character stands up.
    /// GameScene3D logs each new problem once.
    /// @return A static message, or nullptr when no character is waiting to fall.
    const char *ragdoll_problem() const noexcept;
    /// @brief Play an entity's particle effect once now, for example an explosion where a shot landed.
    /// It starts at the entity's current place, so move the entity first. This works whether the
    /// ParticleEmitter3D is enabled or not, particles that are still flying stay, and nothing is allocated.
    /// For an effect that only plays when asked, save the scene with `loop` and `enabled` off.
    /// @param entity A live entity with ParticleEmitter3D in the active scene.
    /// @return false when the entity has no prepared emitter.
    bool burst_particles(Entity entity) noexcept;
    /// @brief Play an entity's effect file once more from the beginning, at the entity, and let it follow the
    /// entity. Nothing is allocated. With more `copies` in its Vfx3D, earlier plays go on beside it; otherwise, and
    /// when all copies play, the oldest one starts again. A looping effect plays until stop_effect(). For an effect
    /// that only plays when asked, save the scene with `playing` off.
    /// @param effect A live entity with a Vfx3D that has an asset.
    /// @return The play, or an empty one when the entity has no prepared effect.
    EffectPlay3D play_effect(Entity effect) noexcept;
    /// @brief The same at a fixed place, for example where a shot landed.
    /// @param effect As above. It may be anywhere.
    /// @param position Where to play it in the world.
    /// @param up The direction the effect's y axis points: for a hit, away from the wall. Need not be normalised.
    /// @return As above; empty also for a position or direction that is not finite.
    EffectPlay3D play_effect_at(Entity effect, Vec3D position, Vec3D up = {0, 1, 0}) noexcept;
    /// @brief The same on another entity, which it follows.
    /// @param effect As above.
    /// @param target A live entity of the scene with a Transform3D.
    /// @return As above; empty also without the target.
    EffectPlay3D play_effect_on(Entity effect, Entity target) noexcept;
    /// @brief End one play.
    /// @param play What a play_effect function returned.
    /// @param at_once true removes it now; false lets flying particles finish and fades the rest out quickly.
    /// @return false when it had already ended.
    bool stop_effect(EffectPlay3D play, bool at_once = false) noexcept;
    /// @brief Test whether a play still shows something or will.
    /// @param play What a play_effect function returned.
    /// @return true until it has ended.
    bool effect_playing(EffectPlay3D play) const noexcept;
    /// @brief Authoring-only: show one entity's effect file at a moment instead of playing it.
    /// @param document_index Object index in the document, an entity with a Vfx3D that has an asset.
    /// @param time_ms Time since the effect started. In a looping effect it goes on counting from round to round.
    /// @return false for any other object, or while a game runs the scene.
    bool preview_effect(uint32_t document_index, uint32_t time_ms) noexcept;
    /// @brief Authoring-only: play the particle effects of a scene that is not running. Effects that play
    /// once start again after a short pause. Performs no allocation.
    /// @param elapsed_ms Time since the last call in milliseconds.
    /// @return true when the scene has an effect to show, so it must be drawn again.
    bool preview_particles(uint32_t elapsed_ms) noexcept;
    /// @brief TriggerVolume3D overlaps that changed during the fixed steps of the last update().
    /// Events are produced inside the step, so they are in the same order as the motion that caused
    /// them, and the storage is reserved when the scene is prepared: reporting an overlap costs no
    /// allocation, and a volume nothing enters or leaves reports nothing at all.
    /// @return The events; empty after an update() with no changes, and valid until the next update().
    const std::vector<TriggerEvent3D> &trigger_events() const noexcept;
    /// @brief The Zone3D boxes and Portal3D openings of the current view, for a debug overlay.
    /// Zones come first, in the pass's slot order, then portals in object order. Passing a camera
    /// answers for that camera - the editor's own view, say - without changing what the game's
    /// last frame decided; passing null reports the last frame's decision.
    /// @param camera The camera to ask for, or null for the last rendered frame's.
    /// @param output Receives up to capacity entries.
    /// @param capacity Entries `output` can hold.
    /// @return How many were written; 0 for a scene with no zones, or an unusable pose.
    size_t zone_debug(const Camera3DValue *camera, ZoneDebug3D *output, size_t capacity) const noexcept;
    /// @brief Same geometry/alpha as rendering. Miss returns false/None without changing output.
    /// @param camera The camera to cast from.
    /// @param x Screen x in pixels.
    /// @param y Screen y in pixels.
    /// @param width Screen width in pixels.
    /// @param height Screen height in pixels.
    /// @param hit Receives the nearest hit.
    /// @param error Receives the reason when picking failed.
    /// @return true on a hit.
    bool pick(const Camera3DValue &camera, float x, float y, uint16_t width, uint16_t height, ScenePick3D &hit,
              Error3D &error) const noexcept;
    /// @brief The four world-space corners of an object's sprite, UI panel, decal, light beam or water, as
    /// drawn for `camera`. Round water gives the rectangle around it.
    /// @param document_index Object index in the document.
    /// @param kind Which surface.
    /// @param camera The camera it faces.
    /// @param output Receives four corners.
    /// @return false when the object has no such surface.
    bool billboard_corners(uint32_t document_index, SceneBillboardKind3D kind, const Camera3DValue &camera,
                           Vec3D *output) const noexcept;
    /// @brief Route a pointer to world-space UI panels through an explicit camera.
    /// @param camera The camera to cast from.
    /// @param x Pointer x in pixels.
    /// @param y Pointer y in pixels.
    /// @param width Viewport width in pixels.
    /// @param height Viewport height in pixels.
    /// @param down true while the button is held.
    /// @param error Receives the reason on failure.
    /// @return What the panel under the pointer did.
    Ui3DAction pointer(const Camera3DValue &camera, float x, float y, uint16_t width, uint16_t height, bool down,
                       Error3D &error);
    /// @brief Route a framebuffer pointer to world-space UI panels through the scene's one active camera.
    /// @param x Pointer x in screen pixels, as blit::pointer gives it.
    /// @param y Pointer y in screen pixels.
    /// @param down true while the button is held.
    /// @param error Receives InvalidCamera when the scene does not have exactly one active camera.
    /// @return What the panel under the pointer did.
    Ui3DAction pointer(float x, float y, bool down, Error3D &error);
    /// @brief Send D-pad navigation to one panel.
    /// @param entity The panel's entity.
    /// @param dx Horizontal move: -1, 0 or 1.
    /// @param dy Vertical move: -1, 0 or 1.
    /// @param accept true to press the focused button.
    /// @param error Receives InvalidHandle when the entity has no panel.
    /// @return What the panel did.
    Ui3DAction navigate_ui(Entity entity, int dx, int dy, bool accept, Error3D &error);
    /// @brief Advance motion, sprite playback and physics to `simulation_time`.
    /// The first call after construction or reset_clock() only seeds the clock.
    /// @param simulation_time Milliseconds on a pause-aware clock.
    void update(uint32_t simulation_time);
    /// @brief Restart the simulation clock at `simulation_time` without advancing anything.
    /// @param simulation_time Milliseconds on the clock update() uses.
    void reset_clock(uint32_t simulation_time) noexcept;
    /// @brief Test whether a scene has been published.
    /// @return true after a successful finish().
    bool active() const noexcept;
    /// @brief Test whether the active scene draws anything.
    /// @return true when it has meshes, ropes, billboards, a Vfx3D, ParticleEmitter3D, Sky3D, Fog3D, Weather3D,
    /// LightBeam3D or Water3D.
    bool has_geometry() const noexcept;
    /// @brief Load a texture image into the active scene, so MeshRenderer3D::texture can switch to it
    /// and update_texture() can change it without reading a file. Call it after a load, outside
    /// update(); a texture a MeshRenderer3D in the scene (or a prefab) names is loaded already.
    /// The texture stays loaded until the next load or restore.
    /// @param texture Project-relative image path, as MeshRenderer3D::texture would name it.
    /// @param error Receives the reason on failure.
    /// @return false without an active scene, or when the image cannot be loaded or exceeds the session budgets.
    bool preload_texture(std::string_view texture, SceneError &error);
    /// @brief Load a reflection into the active scene, so MeshRenderer3D::reflection can switch to it while
    /// the game runs, for example when a sword turns to gold. Call it after a load, outside update(); looks
    /// that a MeshRenderer3D or a material in the scene (or a prefab) uses are loaded already.
    /// The reflection stays loaded until the next load or restore.
    /// @param look The look; Material and None need nothing.
    /// @param picture Project-relative panorama for ReflectionLook3D::Picture, as MeshRenderer3D::reflection_picture would name it.
    /// @param error Receives the reason on failure.
    /// @return false without an active scene, or when the picture cannot be loaded or exceeds the session budgets.
    bool preload_reflection(ReflectionLook3D look, std::string_view picture, SceneError &error);
    /// @brief Load a painted sky into the active scene, so Sky3D::picture can switch to it while the game runs. Call
    /// it after a load, outside update(); the picture a Sky3D in the scene (or a prefab) names is loaded already.
    /// It stays loaded until the next load or restore.
    /// @param picture Project-relative image path, as Sky3D::picture would name it.
    /// @param error Receives the reason on failure.
    /// @return false without an active scene, or when the picture cannot be loaded or exceeds the session budgets.
    bool preload_sky_picture(std::string_view picture, SceneError &error);
    /// @brief Load a cloud shape into the active scene, so Sky3D::cloud_picture can switch to it while the game runs.
    /// Otherwise like preload_sky_picture().
    /// @param picture Project-relative image path, as Sky3D::cloud_picture would name it.
    /// @param error Receives the reason on failure.
    /// @return false without an active scene, or when the image cannot be loaded or exceeds the session budgets.
    bool preload_cloud_picture(std::string_view picture, SceneError &error);
    /// @brief Replace a loaded texture's pixels in place: same size, no allocation, no file access.
    /// Every mesh and material showing it, in every view sharing the session, draws the new
    /// pixels from the next render. A later load uploads the image file's pixels again.
    /// @param texture A name preload_texture() loaded or a MeshRenderer3D::texture in the scene names.
    /// @param pixels New SDK RGB565 pixels; dimensions and presence of alpha must match the loaded texture.
    /// @param error InvalidHandle for an unloaded texture, InvalidTexture for another size or alpha layout.
    /// @return false on failure, leaving the pixels unchanged.
    bool update_texture(std::string_view texture, const Texture3DView &pixels, Error3D &error);
    /// @brief Record what render() would draw, as plain values, without rendering. Call it where
    /// you would call render(); a world-space UI panel whose texture changed is uploaded here.
    /// @param packet Receives the values; its vectors keep their capacity.
    /// @param error Receives the reason on failure.
    /// @param navigation_camera A camera to use instead of the scene's, or null.
    /// @param dynamic Sprite billboards it selects go to packet.overlays instead of packet.billboards.
    /// @return false on failure. Scenes with Rope3D segments fail with InvalidHandle: ropes read
    /// the physics world while rendering, so they cannot be recorded.
    bool record(ScenePacket3D &packet, Error3D &error, const Camera3DValue *navigation_camera = nullptr,
                SceneDynamicFilter3D dynamic = {});
    /// @brief Render a recorded packet. Safe on another thread than the simulation's: the
    /// renderer session serialises it with prepare(), finish(), render() and other executes.
    /// @param packet A packet from record().
    /// @param surface The target, render_width() x render_height() RGB565.
    /// @param depth Receives the frame's depth (see Renderer3D::depth_capture) while the session
    /// is still locked, or null. Needs set_depth_capture(true).
    /// @param error Receives the reason on failure.
    /// @return false with InvalidHandle when another scene was published since the packet was recorded.
    bool execute(const ScenePacket3D &packet, blit::Surface &surface, uint16_t *depth, Error3D &error);
    /// @brief Renderer3D::set_depth_capture on the session's renderer, creating the renderer if needed.
    /// @param enabled true to capture.
    /// @param error Receives the reason on failure.
    /// @return false on failure.
    bool set_depth_capture(bool enabled, Error3D &error);
    /// @brief Depth of the last render() on the session's renderer; see Renderer3D::depth_capture.
    /// @return Null while capture is off.
    const uint16_t *depth_capture() const noexcept;
    /// @brief Counts scene publications on the session: it changes whenever finish() publishes a scene.
    /// @return The current epoch.
    uint64_t epoch() const noexcept;
    /// @brief Current counters.
    /// @return A copy of the stats.
    Scene3DStats stats() const noexcept;
    /// @brief The most recent prepare failure.
    /// @return The error; lives as long as this view.
    const SceneError &last_error() const noexcept;
    /// @brief Immutable CPU ownership for cached travel/preload, never renderer handles.
    /// @return The staged or active scene's resources, or empty.
    std::shared_ptr<const void> retained_resources() const noexcept;
    /// @brief Bytes retained_resources() holds.
    /// @return The size, counted against GameScene's cache budget.
    size_t retained_resource_bytes() const noexcept;

  private:
    friend class Reprojection3D;
    friend class GameScene3D;
    // The .audio.json files of the effects in the scene that prepare() just made ready.
    std::vector<std::string> effect_audio() const;
    // Calls play(context, audio, cue) for every sound the effects have reached since the last call.
    void take_effect_sounds(void *context, void (*play)(void *context, const std::string &audio, const std::string &cue)) noexcept;
    // pick(), or what a pointer reaches: that passes through beams.
    bool pick_surface(const Camera3DValue &, float x, float y, uint16_t width, uint16_t height, bool beams, ScenePick3D &,
                      Error3D &) const noexcept;
    // With `raw` the surface must have the render size. `raw` then receives the layers, weather included,
    // instead of the picture. `held` draws held things in front of the world.
    bool render_frame(blit::Surface &, Error3D &, const Camera3DValue *, detail::ScreenLayers3D *raw, bool held = true);
    // With `raw` it receives the layers instead of the picture; weather and particles stay in the picture.
    bool execute_frame(const ScenePacket3D &, blit::Surface &, uint16_t *, Error3D &, detail::ScreenLayers3D *raw);
    // `lanes` is the renderer when its second core is free to help, or null.
    bool present_layers(blit::Surface &, const detail::ScreenLayers3D &, Error3D &, Renderer3D *lanes = nullptr);
    // Draws the layers on the 3D picture in place, then enlarges it to the screen.
    bool present_view(blit::Surface &view, blit::Surface &screen, const detail::ScreenLayers3D &, Error3D &, Renderer3D *lanes = nullptr);
    // The particles a raw render_frame() left out of its picture.
    ParticleList3D frame_particles() const noexcept;
    // Draws particles over a picture. Presenting thread only. Those the player holds wait for the second call, which
    // comes after the weather.
    void present_particles(const ParticleList3D &, const Camera3DValue &, const ParticlePicture3D &) noexcept;
    void present_held_particles(const ParticlePicture3D &) noexcept;
    // Rain or snow over a whole picture, tested against its depth plus `key_offset`. Presenting thread only.
    void present_weather(const Weather3DValue &, const Camera3DValue &, const effects::Band &, uint16_t key_offset) noexcept;
    bool preload_sky_image(std::string_view picture, bool clouds, SceneError &error);
    // Renderer3D::view_sky_picture of the session's renderer.
    bool view_sky_picture(const Sky3DValue &, const Camera3DValue &, int width, int height, effects::SkyPicture &) const noexcept;
    struct Impl;
    std::unique_ptr<Impl> impl_;
  };
  BLIT3D_VARIANT_END
}
