#include "scene_3d.hpp"
#include "project_assets.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"
#include "camera_rig_3d.hpp"
#include "capsule_move_3d.hpp"
#include "collider_query_3d.hpp"
#include "scene_particles_3d.hpp"
#include "scene_effects_3d.hpp"
#include "scene_text.hpp"
#include "scene_billboards.hpp"
#include "post_fx_3d.hpp"
#include "screen_layers_3d.hpp"
#include "day_cycle_3d.hpp"
#include "spatial_audio_3d.hpp"
#include "../three_d/billboard_math.hpp"
#include "../three_d/detail/cpu_profile.hpp"
#include "../three_d/detail/sky_picture.hpp"
#include "../three_d/detail/water.hpp"
#include "../three_d/detail/weather.hpp"
#include "../three_d/ragdoll_3d.hpp"
#include "../three_d/round_shadow_3d.hpp"
#include "../three_d/skeleton_3d.hpp"
#include "../three_d/vec3d_math.hpp"
#include "scene_threads.hpp"
#include "engine/engine.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <type_traits>
#include <vector>

namespace sdk {
BLIT3D_VARIANT_BEGIN
  namespace {
    // One fixed simulation step is one engine update.
    constexpr uint32_t step_ms = blit::update_interval_ms;
    constexpr float step_seconds = step_ms / 1000.0f;
    // One uint64_t mask covers the zone graph, which is what the measured pass scales
    // with: 14.9 us a frame at four zones against 29.7 us at sixty-four, so about 0.25 us
    // per extra zone (miyoo-portals.json).
    constexpr uint16_t max_visibility_zones = 64;
    // Slot value meaning "this object belongs to no zone", which is also the index of the
    // unzoned slice in the bucket tables.
    constexpr uint16_t no_zone = max_visibility_zones;
    constexpr uint16_t no_link = UINT16_MAX;
    // TriggerVolume3D is bounded the way Zone3D is, which bounds the overlap bitset to
    // max_triggers words-per-trigger of storage prepared with the scene.
    constexpr uint16_t max_triggers = 64;
    constexpr uint16_t no_trigger = max_triggers;
    // The category bit a query mask tests. Written here rather than borrowed from
    // collision_query.hpp, which brings the 2D Box/Point vocabulary with it; the 3D components use
    // the same 0..31 categories and the same mask width, so one vocabulary still covers both.
    constexpr uint32_t category_bit(uint32_t category) noexcept {
      return category < 32 ? uint32_t(1) << category : 0;
    }
    struct GpuMesh {
      Renderer3D *renderer = nullptr;
      Mesh3D handle{};
      std::shared_ptr<const MeshAsset3D> asset;
      size_t primitive = 0;
      bool scrollable = false;
      bool compact = false;
      ~GpuMesh() { if(handle) { Error3D error; renderer->destroy(handle, error); } }
    };
    // Pack only the referenced vertices so another primitive's extent cannot reduce position precision.
    struct CompactPrimitive3D {
      std::vector<uint32_t> indices;
      std::vector<Vertex3D> vertices;
      std::vector<Color3D> colors;

      void pack(const MeshAsset3D &asset, size_t primitive, std::vector<uint32_t> *gather = nullptr) {
        std::vector<uint32_t> local(asset.vertices.size(), scene_end);
        indices.clear(); vertices.clear(); colors.clear();
        const auto &source = asset.primitives[primitive].indices;
        indices.reserve(source.size());
        for(const auto index : source) {
          auto &slot = local[index];
          if(slot == scene_end) {
            slot = uint32_t(vertices.size());
            if(gather) gather->push_back(index);
            vertices.push_back(asset.vertices[index]);
            if(!asset.colors.empty()) colors.push_back(asset.colors[index]);
          }
          indices.push_back(slot);
        }
      }
      Mesh3DView view(bool scrollable) const noexcept {
        return {vertices.data(), vertices.size(), indices.data(), indices.size(),
                colors.empty() ? nullptr : colors.data(), scrollable};
      }
    };
    // One limp character's storage, taken from a pool the scene reserves at prepare.
    struct RagdollSlot3D {
      RagdollBody3D body;
      // Each bone's palette matrix in world space at the moment the body was let go. The bone's
      // motion since then goes in front of it, so bind poses and entity scale are already in here.
      Affine3D start[skeleton3d_max_bones];
      uint32_t collision_mask = UINT32_MAX;
      // The entity's world pose the last written mesh was relative to, and whether the body moved
      // since. Both are needed: the body stays put in the world while its entity may be moved.
      Affine3D written_world{};
      bool dirty = false;
      bool used = false;
    };
    // One Ragdoll3D component. These live in their own list, not in Object3D, so a scene without the
    // component polls nothing for it.
    struct LimpControl3D {
      uint32_t object = scene_end;
      // The live component as last read and validated.
      Ragdoll3D value{};
      // This body cannot fall at all: wait for an edit instead of trying on every step.
      bool failed = false;
    };
    // One component of the scene's surroundings. Like Ragdoll3D they live in their own lists, so scenes
    // without them poll nothing and Object3D stays small.
    template<class T> struct Surrounding3D {
      uint32_t object = scene_end;
      // The live component as last read and validated.
      T value{};
      // How far its clouds, drops or ripples have moved: turns, or seconds for Weather3D.
      double clock = 0;
      // Sky3D::time with the small steps of a slow day that its float would lose.
      double hours = 0;
      // How far Sky3D::picture_speed has turned the picture, in turns.
      double turned = 0;
    };
    struct Surroundings3D {
      std::vector<Surrounding3D<Sky3D>> skies;
      std::vector<Surrounding3D<Fog3D>> fogs;
      std::vector<Surrounding3D<Weather3D>> weathers;
      std::vector<Surrounding3D<Water3D>> waters;
      std::vector<Surrounding3D<LightBeam3D>> beams;
      std::vector<Surrounding3D<RoundShadow3D>> round_shadows;
      // Whether the renderer draws an Environment3DValue for this scene; beams are billboards, and round
      // shadows only darken what something else has drawn.
      bool drawn() const noexcept { return !skies.empty() || !fogs.empty() || !weathers.empty() || !waters.empty(); }
      // Calls f(list, validator) for every kind and stops at the first false.
      template<class F> bool each(F &&f) {
        return f(skies, validate_sky3d) && f(fogs, validate_fog3d) && f(weathers, validate_weather3d) &&
               f(waters, validate_water3d) && f(beams, validate_light_beam3d) && f(round_shadows, validate_round_shadow3d);
      }
    };
    // One Animator3D's prepared rig: the skeleton, its player and a target per primitive. A target
    // either rewrites a private mesh or places a shared static mesh through a single bone pose.
    // Draw3D instances are destroyed before either kind of mesh by ~Prepared3D.
    struct SkinnedRig3D {
      // The asset being deformed. Its `skin` array is parallel to `vertices`, so a skinned asset is
      // skinned throughout: there is no half-skinned mesh to reason about, and no copy to keep.
      std::shared_ptr<const MeshAsset3D> asset;
      std::shared_ptr<const SkeletonAsset3D> skeleton;
      std::shared_ptr<const AnimationAsset3D> animations;
      Renderer3D *renderer = nullptr;
      static constexpr uint8_t no_rigid_bone = UINT8_MAX;
      struct Target {
        Mesh3D mesh{};
        uint8_t rigid_bone = no_rigid_bone;
        // Last applied pose; changing clips or failing an update must not discard it.
        Affine3D rigid_pose{};
        // Asset vertex index behind each local slot, in the order create_dynamic_mesh() numbered
        // them: the blend reads rest vertices through this list and writes the two streams below in
        // the order update_dynamic_mesh() expects.
        std::vector<uint32_t> gather;
        // Blend output, reused every step and handed straight to update_dynamic_mesh().
        std::vector<Vec3D> position;
        std::vector<Vec3D> normal;
        // Weight of the heavier bone in 0 to 1, per slot, converted from the file's 256ths at
        // prepare. The blend's hot loop then holds no divide: on a Cortex-A7 one divide per vertex
        // per frame is a real charge for a number that never changes.
        std::vector<float> weight;
      };
      std::vector<Target> targets;
      // Bones in skeleton slot order, with authored inverse binds resolved once, so a step pays no
      // matrix inversion at all.
      std::vector<SkeletonBone3D> bones;
      // palette[bone] = this step's bone world pose * inverse bind; recomputed in place.
      std::vector<Affine3D> palette;
      // Clocks, fades and the upper-body layer. It borrows `bones` and the clips in `animations`.
      SkeletonPlayer3D player;
      // The entity this rig belongs to, so the per-step pass can read its Animator3D flags.
      uint32_t object = scene_end;
      // Vertices blended and rewritten on the last animated step, summed over the primitives; 0
      // means this rig cost nothing.
      uint32_t vertices = 0;
      // A palette or mesh update the renderer refused: the rig stops animating instead of failing
      // the same way every step, and its meshes keep the last pose that was accepted.
      bool broken = false;
      // The player version whose pose is currently written into the meshes, and whether anything has
      // been written at all. A paused clip (speed 0, or a non-looping clip past its end) changes
      // nothing, so the guard lets a frame skip the palette, the blend and the rewrite entirely: a frozen
      // character then costs nothing instead of paying its full skinning bill to stand still.
      uint32_t written_version = 0;
      bool written = false;
      // Set while the character is limp: the body then owns the palette and the clip clock stands.
      RagdollSlot3D *ragdoll = nullptr;
      ~SkinnedRig3D() {
        if(!renderer) return;
        Error3D error;
        for(const auto &target : targets) if(target.mesh) renderer->destroy(target.mesh, error);
      }
    };
    struct GpuTexture {
      Renderer3D *renderer = nullptr;
      Texture3D handle{};
      std::shared_ptr<const TextureAsset3D> asset;
      std::shared_ptr<const SpriteAsset3D> sprite;
      std::shared_ptr<const DecalAsset3D> decal;
      // None for a texture to draw with; otherwise a picture to mirror, made from `asset` for Picture.
      ReflectionLook3D look = ReflectionLook3D::None;
      // What a Sky3D uses it for, and a picture's colours.
      enum class SkyUse : uint8_t { None, Picture, Clouds } sky_use = SkyUse::None;
      Sky3DValue sky{};
      // Scene3D::update_texture changed the pixels, so a later prepare must upload the file's pixels again.
      bool modified = false;
      ~GpuTexture() { if(handle) { Error3D error; renderer->destroy(handle, error); } }
    };
    template<class T> void retain_unique(std::vector<std::shared_ptr<T>> &values, std::shared_ptr<T> value) {
      if(value && std::find(values.begin(), values.end(), value) == values.end()) values.push_back(std::move(value));
    }
    struct CpuResources {
      std::shared_ptr<ProjectAssets> assets;
      std::vector<std::shared_ptr<const MeshAsset3D>> meshes;
      std::vector<std::shared_ptr<const MaterialAsset3D>> materials;
      std::vector<std::shared_ptr<const TextureAsset3D>> textures;
      std::vector<std::shared_ptr<const SpriteAsset3D>> sprites3d;
      std::vector<std::shared_ptr<const SpriteAsset>> sprites;
      std::vector<std::shared_ptr<ImageAsset>> images;
      std::vector<std::shared_ptr<const DecalAsset3D>> decals3d;
      std::vector<std::shared_ptr<const nlohmann::json>> ui_layouts;
      // The rig files an Animator3D named. The rig objects themselves are owned by Prepared3D, like
      // the renderer-handle wrappers, because a CpuResources snapshot can outlive the renderer that
      // a rig's mesh handles belong to.
      std::vector<std::shared_ptr<const SkeletonAsset3D>> skeletons;
      std::vector<std::shared_ptr<const AnimationAsset3D>> animations;
      std::map<std::string, std::shared_ptr<const SkeletonAsset3D>, std::less<>> skeleton_names;
      std::map<std::string, std::shared_ptr<const AnimationAsset3D>, std::less<>> animation_names;
      // Bytes the prepared rigs hold, summed at prepare by prepare_rig() and folded into bytes() so
      // the scene's own budget report shows what animating costs, not just what drawing costs.
      size_t rig_bytes = 0;
      // The validated asset each authored name resolved to, so a later prepare in
      // the same generation (travel to a retained scene) can skip path resolution.
      std::map<std::string, std::shared_ptr<const MeshAsset3D>, std::less<>> mesh_names;
      std::map<std::string, std::shared_ptr<const MaterialAsset3D>, std::less<>> material_names;
      std::map<std::string, std::shared_ptr<const SpriteAsset3D>, std::less<>> sprite_names;
      std::map<std::string, std::shared_ptr<const TextureAsset3D>, std::less<>> texture_names;
      std::map<std::string, std::shared_ptr<const DecalAsset3D>, std::less<>> decal_names;
      std::map<std::string, std::shared_ptr<const detail::NativeCueClip>, std::less<>> audio_names;
      size_t audio_bytes=0;
      std::map<std::string, std::shared_ptr<const detail::EffectAsset3D>, std::less<>> effect_names;
      void retain(const detail::EffectAsset3D &effect) {
        for(const auto &layer : effect.layers) {
          retain_unique(decals3d, layer.image);
          if(layer.sprite) {
            retain_unique(sprites3d, layer.sprite);
            retain_unique(sprites, layer.sprite->sprite);
            retain_unique(images, layer.sprite->sprite->image);
          }
          if(!layer.mesh) continue;
          retain_unique(meshes, layer.mesh);
          for(const auto &primitive : layer.mesh->primitives) retain(primitive.material);
        }
      }
      void retain(std::shared_ptr<const MaterialAsset3D> value) {
        if(!value) return;
        retain_unique(textures, value->texture);
        retain_unique(textures, value->reflection_picture);
        retain_unique(materials, std::move(value));
      }
      size_t bytes() const noexcept {
        size_t result = sizeof(*this) + meshes.capacity() * sizeof(meshes[0]) +
                        materials.capacity() * sizeof(materials[0]) + textures.capacity() * sizeof(textures[0]);
        for(const auto &value : meshes) result += value->byte_cost;
        for(const auto &value : materials) result += value->byte_cost;
        for(const auto &value : textures) result += value->byte_cost;
        result += sprites3d.capacity()*sizeof(sprites3d[0]) + sprites.capacity()*sizeof(sprites[0]) +
                  images.capacity()*sizeof(images[0]) + ui_layouts.capacity()*sizeof(ui_layouts[0]);
        for(const auto &value : sprites3d) result += value->byte_cost;
        for(const auto &value : sprites) result += value->byte_cost;
        for(const auto &value : images) result += value->byte_cost;
        for(const auto &value : ui_layouts) result += ProjectAssets::byte_cost(value);
        result += decals3d.capacity() * sizeof(decals3d[0]);
        for(const auto &value : decals3d) result += value->byte_cost;
        result += skeletons.capacity() * sizeof(skeletons[0]) + animations.capacity() * sizeof(animations[0]);
        for(const auto &value : skeletons) result += value->byte_cost;
        for(const auto &value : animations) result += value->byte_cost;
        result += rig_bytes;
        const auto names = [&](const auto &map) {
          // 5 pointers approximate a std::map red-black-tree node (three links, colour and allocator header).
          for(const auto &[name, value] : map) result += name.capacity() + sizeof(value) + 5 * sizeof(void *);
        };
        names(mesh_names); names(material_names); names(sprite_names); names(texture_names); names(decal_names);
        names(skeleton_names); names(animation_names);
        names(audio_names); result += audio_bytes;
        names(effect_names);
        for(const auto &[name, effect] : effect_names) { (void)name; result += effect->byte_cost; }
        return result;
      }
    };
    struct Object3D {
      uint32_t document_index = 0;
      Entity entity{};
      // Polling reads every flag of every object each step: kept together, next to the entity and
      // pose, they cost one or two cache lines instead of one line each.
      bool has_transform = false, has_mesh = false, has_camera = false, has_light = false, has_motion = false,
           has_post_fx = false, has_emitter = false, has_audio_zone = false, has_sprite = false,
           has_ui = false, has_decal = false, has_uv_scroll = false, has_parent = false,
           has_rigid_body = false, has_collider = false, has_velocity = false, has_joint = false,
           has_rope = false, has_zone = false, has_visibility_zone = false, has_portal = false,
           has_membership = false, has_lod = false, has_animator = false, has_controller = false,
           has_trigger = false, has_rig_view = false, has_ragdoll = false, has_particles = false, has_effect = false;
      bool alive = true, render_sampled = false, render_shifted = false;
      // The player holds it: its MeshRenderer3D or one above it says so; see refresh_carried().
      bool carried = false;
      Transform3D transform{};
      Transform3D render_transform{};
      MeshRenderer3D mesh{};
      Camera3D camera{};
      Light3D light{};
      Motion3D motion{};
      // The texture MeshRenderer3D::texture names, and a count that changes with each tint/texture change.
      Texture3D named_texture{};
      // What MeshRenderer3D::reflection mirrors; empty for Material and None.
      Texture3D reflection{};
      uint32_t material_version = 0;
      // Bumped when a component changes anything the renderer's per-instance options or
      // shadow flag depend on, so those two calls stop running for every draw every frame.
      // Measured on device: applying them unconditionally costs +0.8% of a 125-draw frame
      // (call overhead; the Pip3D setter walk behind it is free), docs/3DPerformance.md.
      uint32_t options_version = 0;
      Sprite3D sprite{};
      Ui3D ui{};
      Decal3D decal{};
      UvScroll3D uv_scroll{};
      PostFx3D post_fx{};
      AudioEmitter3D emitter{};
      AudioZone3D audio_zone{};
      uint32_t audio_voice=scene_end;
      double uv_u=0, uv_v=0;
      uint32_t sprite_draw=scene_end, ui_draw=scene_end, decal_draw=scene_end;
      // The mesh drawn at each Lod3D level, owned by the scene's CPU resources; index 0 is
      // MeshRenderer3D::mesh and mesh_asset is that same pointer. Levels the component does
      // not use are never indexed.
      const MeshAsset3D *mesh_asset=nullptr, *mesh_levels[3]={nullptr,nullptr,nullptr};
      RigidBody3D rigid_body{};
      Collider3D collider{};
      // Where this entity sits in the scene's collider table, or scene_end when it has no Collider3D.
      uint32_t collider_slot = scene_end;
      CharacterController3D controller{};
      TriggerVolume3D trigger{};
      // The view this entity's Camera3D is held by, plus the object its target names.
      CameraRig3D rig_view{};
      uint32_t rig_target_document = scene_end, rig_target_object = scene_end;
      // Where the rig's eye stood last step, so smoothing has something to ease from. Not authored:
      // seeded on the rig's first step.
      Vec3D rig_eye{0, 0, 0};
      bool rig_seeded = false;
      // The hull vertices a Convex Collider3D names, resolved at prepare. A poll may not read a
      // file (the asset service throws), so queries use this pointer instead of the asset service.
      const MeshAsset3D *convex_hull = nullptr;
      Velocity3D velocity{}, published_velocity{};
      Joint3D joint{};
      Rope3D rope{};
      BuoyancyZone3D zone{};
      // Zone3D / Portal3D / ZoneMember3D. Named away from the buoyancy zone so one
      // entity can carry both, which is what an underwater room would need.
      Zone3D visibility_zone{};
      Portal3D portal{};
      ZoneMember3D membership{};
      Lod3D lod{};
      Animator3D animator{};
      // Dense TriggerVolume3D slot, so the overlap bitset is indexed by slot rather than searched.
      uint16_t trigger_slot = no_trigger;
      // Vertical speed the controller carries between calls, so a fall spans frames without the game
      // tracking it; 0 while grounded. Not authored, so not part of the component.
      float fall_speed = 0;
      // The rig prepared for this entity, or null when it has none. Non-null means the entity's
      // skinned primitives are drawn through this rig's dynamic meshes, so a live edit that would
      // need a different mesh set is a reload rather than a re-skin.
      SkinnedRig3D *rig = nullptr;
      uint32_t parent_document = scene_end, parent_object = scene_end;
      uint32_t joint_a_document = scene_end, joint_b_document = scene_end;
      uint32_t portal_a_document = scene_end, portal_b_document = scene_end;
      uint32_t membership_document = scene_end;
      uint32_t portal_a_object = scene_end, portal_b_object = scene_end;
      uint32_t membership_object = scene_end;
      // Dense zone index for a Zone3D entity, and the zone whose draw bucket this object's
      // submissions sit in (its own, its ZoneMember3D target, or its placement zone found at
      // load). no_zone means always submitted.
      uint16_t zone_slot = no_zone, visibility_slot = no_zone;
      // World-space AABB of a Zone3D box, computed once per prepare from the object's world
      // pose so the per-frame pass only reads it.
      float zone_low[3] = {0, 0, 0}, zone_high[3] = {0, 0, 0};
      // Lod3D swap points, compacted at prepare: lod_count is 0 without the component, else
      // the number of levels that actually name a mesh the earlier level does not already
      // draw (1 or 2). lod_dist2[level] is the square of the distance past which that level is
      // drawn, so the frame's choice is a compare of squared distances - no square root per
      // object per frame - and lod_field[level] records which authored field that threshold
      // came from, so editing dist_1 or dist_2 live moves the right one. lod_level is the
      // level chosen for the frame being drawn.
      float lod_dist2[2] = {0, 0};
      uint8_t lod_field[2] = {0, 0};
      uint8_t lod_count = 0, lod_level = 0;
      // Mirrors ZoneMember3D::zone so a live change is detectable without comparing
      // resolved object indices (an invalid zone and an unresolved one both store
      // scene_end). Portal3D needs no mirror: object.portal holds its handles.
      Entity membership_entity{};
      Entity parent_entity{}, joint_a_entity{}, joint_b_entity{};
      Affine3D world{}, published_parent{}, physics_matrix{};
      Affine3D render_world{};
      Vec3D physics_scale{1, 1, 1};
      Transform3D published_transform{};
      RigidBody3D applied_body{};
      uint32_t applied_category=0, applied_mask=UINT32_MAX;
      Rope3D applied_rope{};
      PhysicsConstraintDesc3D applied_joint{};
      PhysicsBody3D body_handle{};
      PhysicsConstraint3D joint_handle{};
      PhysicsRope3D rope_handle{};
    };
    struct Draw3D {
      size_t object = 0;
      Instance3D instance{};
      // The primitive's material before the MeshRenderer3D tint and texture switches.
      Texture3D texture{};
      Color3D color{};
      // What the primitive's material mirrors, before MeshRenderer3D's own settings.
      Reflection3DValue reflection{};
      // Bit per Object3D::lod_level value this instance is the mesh to draw. Bit 0 is
      // MeshRenderer3D::mesh, so an entity without Lod3D holds bit 0 only and a scene with no
      // Lod3D submits exactly what it did before; testing a level is one AND.
      uint8_t lod_mask = 1;
      // Object3D::material_version last applied to this instance.
      uint32_t material_version = 0;
      // Object3D::options_version last applied to this instance.
      uint32_t options_version = 0;
      Mesh3D scroll_mesh{};
      // Set only on the base draw of a rigid target (including when this draw fills a LOD gap).
      const Affine3D *bone_pose = nullptr;

      Affine3D world_pose(const Affine3D &object_pose) const noexcept {
        // The renderer applies the inverse transpose of the combined linear transform to normals.
        return bone_pose ? affine3d_multiply(object_pose, *bone_pose) : object_pose;
      }
    };
    // A contiguous run of one container belonging to one zone, so the pass submits a range
    // instead of searching: slices[zone] for zone < zone_count, slices[zone_count] for the
    // unzoned run. Offsets stay valid across frames because bucketing only reorders.
    struct ZoneSlice {
      uint32_t offset = 0, count = 0;
    };
    // One direction of one Portal3D, walked as a linked list per zone so a frame only
    // visits the doors that actually touch a room it has reached.
    struct ZoneLink {
      uint16_t zone = 0, other = 0;
      uint32_t portal = 0;
      uint16_t next = no_link;
    };
    struct RopeDraw3D {
      size_t object = 0;
      uint16_t segment = 0;
      Instance3D instance{};
      // Rope3D carries its own appearance, so one version covers tint, shadow flag and
      // options for every segment of the rope.
      uint32_t options_version = 0;
    };
    // Which Lod3D level a view point draws: how many of the object's swap points that point
    // has passed. Squared distances throughout, so a level costs no square root. An object
    // without Lod3D has no swap points and is always level 0, which is why selection cannot
    // change a scene that does not use the component.
    static bool is_flat(const Camera3DValue &camera) noexcept { return camera.projection == Projection3D::Flat; }
    // Where billboards are seen from. A flat camera's rays are parallel, as if it stood very far away.
    static Vec3D billboard_eye(const Camera3DValue &camera) noexcept {
      Vec3D forward, right, up;
      if(!is_flat(camera) || !camera_basis3d(camera, forward, right, up)) return camera.position;
      constexpr float away = 1e7f;
      return {camera.position.x - forward.x * away, camera.position.y - forward.y * away, camera.position.z - forward.z * away};
    }
    // From the camera to a place. Of a flat camera only what shows on the screen: how far away it stands means nothing.
    static Vec3D seen_offset(const Camera3DValue &camera, Vec3D place) noexcept {
      const auto offset = vec3d_subtract(place, camera.position);
      Vec3D forward, right, up;
      if(!is_flat(camera) || !camera_basis3d(camera, forward, right, up)) return offset;
      const float along = float(vec3d_dot(offset, forward));
      return {offset.x - forward.x * along, offset.y - forward.y * along, offset.z - forward.z * along};
    }
    // `shown` is the part of the camera's height that reaches the screen; the rest is a guard band.
    static uint8_t lod_level_for(const Object3D &object, const Camera3DValue &camera, float shown = 1) noexcept {
      float distance2;
      if(is_flat(camera)) {
        // Everything has one size on the screen: that of a lens of 60 degrees at this distance.
        constexpr float lens = .8660254f;
        const float distance = camera.view_height * shown * lens;
        distance2 = distance * distance;
      } else {
        const float dx = object.render_world.m[3] - camera.position.x, dy = object.render_world.m[7] - camera.position.y,
                    dz = object.render_world.m[11] - camera.position.z;
        distance2 = dx * dx + dy * dy + dz * dz;
      }
      uint8_t level = 0;
      while(level < object.lod_count && distance2 >= object.lod_dist2[level]) ++level;
      // The cheaper levels draw their mesh as authored, which would stand a dead body up again.
      if(level && object.rig && object.rig->ragdoll) return 0;
      return level;
    }
    std::string_view path_text(const char (&text)[path_field_size]) noexcept {
      return {text, size_t(std::find(text, text + path_field_size, '\0') - text)};
    }
    // A point or spot light's world value plus the object that carries it, for the choice of slots.
    struct LampValue {
      Light3DValue value{};
      // no_object for an effect's light, whose room was tested before.
      uint16_t object = 0;
    };
    constexpr uint16_t no_object = UINT16_MAX;
    // Every per-object component runtime_values() copies, except Transform3D and Parent3D, with the
    // flag that says the object was prepared with it. ParticleEmitter3D, Ragdoll3D and the
    // surroundings are polled from lists of their own.
    template<class Visit> void each_component(Object3D &object, Visit &&visit) {
      visit(object.has_mesh, object.mesh);
      visit(object.has_collider, object.collider);
      visit(object.has_camera, object.camera);
      visit(object.has_light, object.light);
      visit(object.has_motion, object.motion);
      visit(object.has_rigid_body, object.rigid_body);
      visit(object.has_velocity, object.velocity);
      visit(object.has_joint, object.joint);
      visit(object.has_rope, object.rope);
      visit(object.has_zone, object.zone);
      visit(object.has_sprite, object.sprite);
      visit(object.has_ui, object.ui);
      visit(object.has_visibility_zone, object.visibility_zone);
      visit(object.has_portal, object.portal);
      visit(object.has_membership, object.membership);
      visit(object.has_lod, object.lod);
      visit(object.has_animator, object.animator);
      visit(object.has_controller, object.controller);
      visit(object.has_trigger, object.trigger);
      visit(object.has_rig_view, object.rig_view);
      visit(object.has_decal, object.decal);
      visit(object.has_uv_scroll, object.uv_scroll);
      visit(object.has_post_fx, object.post_fx);
      visit(object.has_emitter, object.emitter);
      visit(object.has_audio_zone, object.audio_zone);
    }
    // A component in the World and the object's copy of it. Both stay where they are while
    // World::structure_version() does.
    struct PolledComponent {
      const void *live = nullptr, *cached = nullptr;
      size_t size = 0;
    };
    // One object's run of Prepared3D::polled.
    struct ObjectPoll {
      const Transform3D *transform = nullptr;
      uint32_t first = 0, count = 0;
      // The last full check of this object passed, so equal bytes need no second one.
      bool settled = false;
    };
    struct Prepared3D {
      Renderer3D *renderer = nullptr;
      const SceneRuntime *runtime = nullptr;
      std::shared_ptr<CpuResources> cpu;
      std::vector<Object3D> objects;
      // Sorted stable handles, not component pointers.
      std::vector<Entity> entities;
      // Owners also retain unplaced-prefab resources until this scene is retired.
      std::vector<std::shared_ptr<GpuMesh>> meshes;
      std::vector<std::shared_ptr<GpuTexture>> textures;
      // Textures MeshRenderer3D::texture may switch to at runtime, by authored name.
      std::map<std::string, std::shared_ptr<GpuTexture>, std::less<>> texture_names;
      // Pictures MeshRenderer3D::reflection may switch to at runtime, at most one per look and image.
      std::vector<std::shared_ptr<GpuTexture>> reflections;
      const GpuTexture *reflection(ReflectionLook3D look, const TextureAsset3D *picture = nullptr) const noexcept {
        for(const auto &value : reflections) if(value->look == look && value->asset.get() == picture) return value.get();
        return nullptr;
      }
      // Images Sky3D::picture and cloud_picture may switch to at runtime, at most one per image and use.
      std::vector<std::shared_ptr<GpuTexture>> sky_images;
      // Null for an image that was never loaded.
      const GpuTexture *sky_image(const char (&path)[path_field_size], GpuTexture::SkyUse use) const noexcept {
        const auto image = cpu->texture_names.find(path_text(path));
        if(image != cpu->texture_names.end())
          for(const auto &value : sky_images) if(value->sky_use == use && value->asset == image->second) return value.get();
        return nullptr;
      }
      std::vector<Draw3D> draws;
      std::unique_ptr<Physics3D> physics;
      std::vector<RopeDraw3D> rope_draws;
      std::vector<uint32_t> document_objects;
      std::vector<size_t> hierarchy, hierarchy_path;
      std::vector<uint8_t> hierarchy_marks;
      // The parent of each entry of `hierarchy`, so a refresh passes over a still object without
      // reading it.
      std::vector<uint32_t> hierarchy_parents;
      // Per object: its world pose must be rebuilt. Cleared only by a refresh that succeeds.
      std::vector<uint8_t> stale_poses;
      std::vector<ObjectPoll> polls;
      std::vector<PolledComponent> polled;
      std::vector<uint32_t> motion_objects;
      std::vector<PhysicsBuoyancyZone3D> zones;
      // Zone graph: zone_slot -> object index, the per-zone draw buckets, and the portal
      // adjacency the BFS walks. Reserved once with the scene; the pass allocates nothing.
      uint16_t zone_count = 0;
      uint16_t zone_object[max_visibility_zones] = {};
      uint16_t link_head[max_visibility_zones] = {};
      std::vector<ZoneLink> links;
      std::vector<ZoneSlice> draw_slices, rope_slices, billboard_slices;
      // The enabled point lights of one frame: the object index plus the world-space value
      // already converted and validated, collected before the camera is known and winnowed to
      // four afterwards. Reserved with the scene, so collecting allocates nothing.
      std::vector<LampValue> lamps;
      // The lights of effects that play now. They only take slots the scene's own lights leave free.
      std::vector<LampValue> effect_lamps;
      // Set when a live edit moved a door's endpoints or re-pinned a member, both of which
      // change the graph or the buckets rather than needing a reload.
      bool zone_links_dirty = true, zone_buckets_dirty = true;
      // What the last frame's pass decided; zone_visible() and the draw loops read it. All
      // ones before a pass has run, which is also the state of a scene with no zones.
      uint64_t visible_zones = ~0ull;
      // transforms_dirty: some entry of stale_poses is set.
      bool hierarchy_dirty = true, transforms_dirty = true;
      // Object3D::carried must be worked out again. An editor's own camera shows nothing as held.
      bool carried_dirty = true, shows_held = true;
      // Call after writing an object's transform, world pose, parent or alive flag.
      void pose_changed(const Object3D &object) noexcept {
        stale_poses[size_t(&object - objects.data())] = 1;
        transforms_dirty = true;
      }
      uint64_t structure_version = 0;
      std::vector<Instance3D> selected;
      std::vector<detail::SceneBillboard3D> billboards;
      std::vector<Billboard3D> selected_billboards;
      // Where beam images are built before they are uploaded. Empty without a LightBeam3D.
      TexturePixels3D beam_image;
      std::vector<uint32_t> uv_objects;
      std::vector<uint32_t> post_fx_objects;
      uint32_t root_post_fx=scene_end;
      detail::PostFx3DPass post_fx;
      thread_detail::Mutex post_fx_mutex;
      // Rain and snow that Reprojection3D draws itself. Null without Weather3D or threads.
      std::unique_ptr<effects::PreparedWeather> screen_weather;
      std::vector<uint32_t> audio_objects;
      detail::SpatialAudio3D audio;
      bool has_audio_zones=false;
      uint32_t pointer_capture=scene_end, pointer_hover=scene_end;
      bool pointer_down=false;
      // Skinned vertices the prepared rigs rewrite per step, summed at prepare. update() reports it
      // in Scene3DStats::skinned_vertices and refuses to exceed the configured ceiling.
      uint32_t skinned_total = 0;
      // Spatial-query bookkeeping, one slot per collider in the level, kept as three parallel arrays
      // so a query walks only what it reads. Object3D carries meshes, materials, rig state and zone
      // slots a query never touches, and at a few hundred colliders chasing those objects dominates
      // the cost of the maths itself.
      // Slot -> object index, for naming the entity a query hit.
      std::vector<uint32_t> colliders;
      // Slot -> the collider measured into world space. Invalid when its entity is gone.
      std::vector<ColliderVolume3D> collider_volumes;
      // Slot -> the world pose that volume was measured from. The refresh re-measures only the slots
      // whose pose has moved since, which is the difference between a level where a door swings and a
      // level being measured again in full for it.
      std::vector<Affine3D> collider_poses;
      // Slot -> that volume's world-aligned bounds as six floats, held apart from the volumes
      // themselves. A measured volume carries three world axes, half sizes, a radius and the shape's
      // identity - over a hundred bytes - and the overlap pass rejects almost every collider before it
      // needs any of that. Reading only these twenty-four bytes per collider is what keeps the pass
      // inside the cache of a 32 KB-L1 device when a level carries a couple hundred of them.
      std::vector<float> collider_aabbs;
      // The camera rigs update() drives, in object order, so a step walks a flat list.
      std::vector<uint32_t> camera_rigs;
      // TriggerVolume3D overlap baseline: trigger slot -> object index, and one bit per object per
      // trigger for the overlaps last seen. Sized with the scene, so an update() where nothing
      // entered or left allocates nothing.
      std::vector<uint32_t> trigger_objects;
      std::vector<uint64_t> trigger_contacts;
      // Hull vertices copied out of a Convex Collider3D's mesh while measuring it, sized at prepare
      // to the widest hull the scene names, so measuring one costs no allocation.
      std::vector<Vec3D> hull_points;
      std::vector<TriggerEvent3D> trigger_events;
      // uint64_t words of trigger_contacts per trigger; 0 when the scene has no triggers.
      uint32_t contact_words = 0;
      // Set when a pose changed, so the next query refreshes the table once rather than for every
      // ray. The refresh itself then only re-measures the colliders that actually moved.
      bool collider_bounds_dirty = true;
      // One rig per Animator3D, in object order, so update() walks a flat list rather than
      // searching objects. Kept alive until the scene is retired, which is what keeps every
      // renderer handle in it alive as long as any instance points at it.
      // One rig per Animator3D, in staging order. Declared after the draw containers so member
      // destruction releases the rig's dynamic meshes only once ~Prepared3D's body has destroyed
      // every instance of them, which is the order the renderer's handle table needs.
      std::vector<std::shared_ptr<SkinnedRig3D>> rigs;
      detail::SceneParticles3D particles;
      detail::SceneEffects3D effects;
      // What the last frame render() drew shows over its meshes, reserved with the scene.
      ParticleFrame3D shown_particles;
      bool any_effects() const noexcept { return !particles.empty() || !effects.empty(); }
      // Storage for characters that go limp, sized at prepare so rigs can point into it.
      std::vector<RagdollSlot3D> ragdolls;
      // The scene's Ragdoll3D components, in object order.
      std::vector<LimpControl3D> limp_controls;
      Surroundings3D surroundings;
      // The round shadows of the last frame render() drew.
      std::vector<RoundShadow3DValue> round_shadows;
      // Vertices rewritten by the last update(); the sum over every rig that was enabled.
      uint32_t skinned_vertices = 0;
      ~Prepared3D() {
        if(renderer) for(const auto &draw : draws) { Error3D error; renderer->destroy(draw.instance, error); }
        if(renderer) for(const auto &piece : effects.pieces) { Error3D error; renderer->destroy(piece.instance, error); }
        if(renderer) for(const auto &draw : rope_draws) { Error3D error; renderer->destroy(draw.instance, error); }
        if(renderer) for(const auto &draw : billboards) { Error3D error; renderer->destroy(draw.handle,error); }
      }
    };
    bool prepared_entity_slot_less(Entity entity, uint16_t slot) { return entity.index() < slot; }
    // Prepared membership is checked over live component rows, not every
    // reserved World slot. Direct field edits are still validated separately.
    struct PreparedEntityCheck {
      const std::vector<Entity> &entities;
      bool unknown = false;
      template<class T> void operator()(Entity entity, const T &) {
        if(unknown) return;
        const auto found = std::lower_bound(entities.begin(), entities.end(), entity.index(), prepared_entity_slot_less);
        unknown = found == entities.end() || found->index() != entity.index() || found->generation() != entity.generation();
      }
    };
    bool fail_scene(SceneError &error, const SceneDocument &doc, const SceneObject *object, const char *message) {
      const auto path = object && object->source < doc.sources().size() ? doc.sources()[object->source].path :
                        doc.sources().empty() ? "" : doc.sources().front().path;
      return detail::scene_error(error, path, object ? object->line : 0, message);
    }
    bool read_reference(const SceneDocument &doc, const SceneObject &source, std::string_view component_name,
                        const char *field_name, uint32_t &target, SceneError &error) {
      std::string_view text = "null";
      const uint16_t type = doc.type_id(component_name);
      if(type != UINT16_MAX) doc.for_each_field(source, type, [&](const SceneObject &, const SceneField &field) {
        if(!std::strcmp(doc.type(type)->fields[field.field].name, field_name)) text = field.value;
      });
      target = scene_end;
      if(text == "null") return true;
      if(!text.empty() && text[0] == '@') target = doc.find_object(text.substr(1), false);
      return target != scene_end || fail_scene(error, doc, &source, "3D component reference has no entity target");
    }

    bool read_object(const SceneDocument &doc, const SceneObject &source, Object3D &object, SceneError &error) {
      Parent3D parent;
      Ragdoll3D ragdoll;
      ParticleEmitter3D particles;
      Vfx3D effect;
      if(!doc.decode(source, object.transform, object.has_transform, error) ||
         !doc.decode(source, ragdoll, object.has_ragdoll, error) ||
         !doc.decode(source, particles, object.has_particles, error) ||
         !doc.decode(source, effect, object.has_effect, error) ||
         !doc.decode(source, parent, object.has_parent, error) ||
         !doc.decode(source, object.mesh, object.has_mesh, error) ||
         !doc.decode(source, object.camera, object.has_camera, error) ||
         !doc.decode(source, object.light, object.has_light, error) ||
         !doc.decode(source, object.motion, object.has_motion, error) ||
         !doc.decode(source, object.rigid_body, object.has_rigid_body, error) ||
         !doc.decode(source, object.collider, object.has_collider, error) ||
         !doc.decode(source, object.velocity, object.has_velocity, error) ||
         !doc.decode(source, object.joint, object.has_joint, error) ||
         !doc.decode(source, object.rope, object.has_rope, error) ||
         !doc.decode(source, object.zone, object.has_zone, error) ||
         !doc.decode(source, object.sprite, object.has_sprite, error) ||
         !doc.decode(source, object.ui, object.has_ui, error) ||
         !doc.decode(source, object.visibility_zone, object.has_visibility_zone, error) ||
         !doc.decode(source, object.portal, object.has_portal, error) ||
         !doc.decode(source, object.membership, object.has_membership, error) ||
         !doc.decode(source, object.lod, object.has_lod, error) ||
         !doc.decode(source, object.animator, object.has_animator, error) ||
         !doc.decode(source, object.controller, object.has_controller, error) ||
         !doc.decode(source, object.trigger, object.has_trigger, error) ||
         !doc.decode(source, object.decal, object.has_decal, error) ||
         !doc.decode(source, object.uv_scroll, object.has_uv_scroll, error) ||
         !doc.decode(source, object.post_fx, object.has_post_fx, error) ||
         !doc.decode(source, object.emitter, object.has_emitter, error) ||
         !doc.decode(source, object.audio_zone, object.has_audio_zone, error) ||
         !doc.decode(source, object.rig_view, object.has_rig_view, error)) return false;
      if(!read_reference(doc, source, "Parent3D", "parent", object.parent_document, error) ||
         !read_reference(doc, source, "Joint3D", "a", object.joint_a_document, error) ||
         !read_reference(doc, source, "Joint3D", "b", object.joint_b_document, error) ||
         !read_reference(doc, source, "Portal3D", "zone_a", object.portal_a_document, error) ||
         !read_reference(doc, source, "Portal3D", "zone_b", object.portal_b_document, error) ||
         !read_reference(doc, source, "ZoneMember3D", "zone", object.membership_document, error)) return false;
      if(!read_reference(doc, source, "CameraRig3D", "target", object.rig_target_document, error)) return false;
      // A zone is a box in the level, so it needs a pose to place it; a portal needs one
      // to say where the opening is. ZoneMember3D carries no geometry of its own, so it
      // is legal on an entity with no Transform3D (a prop pinned to a zone by name).
      // A cheaper mesh only means anything about a mesh that is already drawn, so Lod3D is
      // an option on MeshRenderer3D rather than a way to draw a mesh by itself.
      if(object.has_lod && !(object.has_mesh && *object.mesh.mesh))
        return fail_scene(error, doc, &source, "Lod3D requires a MeshRenderer3D with a mesh on the same entity");
      // A rig deforms the mesh MeshRenderer3D already draws, so Animator3D is an option on that
      // mesh rather than a second way to draw one.
      if(object.has_animator && !(object.has_mesh && *object.mesh.mesh))
        return fail_scene(error, doc, &source, "Animator3D requires a MeshRenderer3D with a mesh on the same entity");
      if(object.has_ragdoll && !object.has_animator)
        return fail_scene(error, doc, &source, "Ragdoll3D needs an Animator3D on the same entity: it drops that character's skeleton");
      // A camera rig is only meaningful on the entity whose view it drives: with no Camera3D there is
      // no view to hold, and the scene would write a Transform3D nothing draws through. The target is
      // checked with the other entity references, after the whole document has been staged.
      if(object.has_rig_view && !object.has_camera)
        return fail_scene(error, doc, &source, "CameraRig3D requires a Camera3D on the same entity");
      if((object.has_visibility_zone || object.has_portal) && !object.has_transform)
        return fail_scene(error, doc, &source, "Zone3D and Portal3D require Transform3D on the same entity");
      if(((object.has_mesh && object.mesh.visible) || object.has_camera || object.has_light || object.has_motion ||
          object.has_collider || object.has_rigid_body || object.has_sprite || object.has_ui || object.has_decal ||
          object.parent_document != scene_end) && !object.has_transform)
        return fail_scene(error, doc, &source, "3D geometry/body/parent/motion requires Transform3D on the same entity");
      if(object.has_rigid_body && object.rigid_body.enabled && !object.has_collider)
        return fail_scene(error, doc, &source, "RigidBody3D requires Collider3D on the same entity");
      if(object.has_velocity && !object.has_rigid_body)
        return fail_scene(error, doc, &source, "Velocity3D requires RigidBody3D on the same entity");
      if(object.has_motion && object.motion.enabled && object.has_collider &&
         (!object.has_rigid_body || object.rigid_body.mode != PhysicsMode3D::Kinematic))
        return fail_scene(error, doc, &source, "Motion3D with a collider requires a kinematic RigidBody3D");
      const char *reason = object.has_transform ? validate_transform3d(object.transform) : nullptr;
      if(!reason && object.has_mesh) reason = validate_mesh_renderer3d(object.mesh);
      if(!reason && object.has_camera) reason = validate_camera3d(object.camera);
      if(!reason && object.has_light) reason = validate_light3d(object.light);
      if(!reason && object.has_motion) reason = validate_motion3d(object.motion);
      if(!reason && object.has_rigid_body) reason = validate_rigidbody3d(object.rigid_body);
      if(!reason && object.has_collider) reason = validate_collider3d(object.collider);
      if(!reason && object.has_velocity) reason = validate_velocity3d(object.velocity);
      if(!reason && object.has_joint) reason = validate_joint3d(object.joint);
      if(!reason && object.has_rope) reason = validate_rope3d(object.rope);
      if(!reason && object.has_zone) reason = validate_buoyancyzone3d(object.zone);
      if(!reason && object.has_sprite) reason = validate_sprite3d(object.sprite);
      if(!reason && object.has_ui) reason = validate_ui3d(object.ui);
      if(!reason && object.has_decal) reason = validate_decal3d(object.decal);
      if(!reason && object.has_post_fx) {
        if(!object.has_camera && object.parent_document!=scene_end)
          return fail_scene(error, doc, &source, "PostFx3D needs a camera or a root entity");
        reason=validate_post_fx3d(object.post_fx);
      }
      if(!reason && object.has_emitter) {
        if(!object.has_transform) return fail_scene(error,doc,&source,"AudioEmitter3D requires Transform3D on the same entity");
        reason=validate_audio_emitter3d(object.emitter);
      }
      if(!reason && object.has_audio_zone) {
        if(!object.has_visibility_zone) return fail_scene(error,doc,&source,"AudioZone3D requires Zone3D on the same entity");
        reason=validate_audio_zone3d(object.audio_zone);
      }
      if(!reason && object.has_uv_scroll) {
        if(!object.has_mesh || !*object.mesh.mesh || !object.has_transform)
          return fail_scene(error, doc, &source, "UvScroll3D requires a MeshRenderer3D with a mesh and Transform3D on the same entity");
        reason = validate_uvscroll3d(object.uv_scroll);
      }
      if(!reason && object.has_visibility_zone) reason = validate_zone3d(object.visibility_zone);
      if(!reason && object.has_portal) reason = validate_portal3d(object.portal);
      if(!reason && object.has_lod) reason = validate_lod3d(object.lod);
      if(!reason && object.has_animator) reason = validate_animator3d(object.animator);
      if(!reason && object.has_ragdoll) reason = validate_ragdoll3d(ragdoll);
      if(!reason && object.has_effect) {
        if(!object.has_transform) return fail_scene(error, doc, &source, "Vfx3D requires Transform3D on the same entity");
        reason = validate_vfx3d(effect);
      }
      if(!reason && object.has_particles) {
        if(!object.has_transform) return fail_scene(error, doc, &source, "ParticleEmitter3D requires Transform3D on the same entity");
        reason = validate_particle_emitter3d(particles);
      }
      if(!reason && object.has_controller) reason = validate_character_controller3d(object.controller);
      if(!reason && object.has_trigger) reason = validate_trigger_volume3d(object.trigger);
      if(!reason && object.has_rig_view) reason = validate_camerarig3d(object.rig_view);
      if(reason) return fail_scene(error, doc, &source, reason);
      if(object.has_mesh && object.mesh.visible && !*object.mesh.mesh)
        return fail_scene(error, doc, &source, "visible MeshRenderer3D requires a .mesh.json asset");
      return true;
    }
    Color3D tinted(Color3D base, uint32_t r, uint32_t g, uint32_t b) noexcept {
      const auto channel = [](uint8_t value, uint32_t tint) { return uint8_t((value * tint + 127) / 255); };
      return {channel(base.r, r), channel(base.g, g), channel(base.b, b)};
    }
    // What a primitive mirrors: MeshRenderer3D's choice, or its material's under the component's strength and tint.
    Reflection3DValue draw_reflection(const Object3D &object, const Draw3D &draw) noexcept {
      const auto &mesh = object.mesh;
      auto value = mesh.reflection == ReflectionLook3D::Material ? draw.reflection : Reflection3DValue{object.reflection};
      if(!value.picture) return {};
      value.strength *= mesh.reflection_strength;
      value.tint = tinted(value.tint, mesh.reflection_r, mesh.reflection_g, mesh.reflection_b);
      return value;
    }
    MeshRenderOptions3D render_options(const Object3D &object, const Draw3D &draw) noexcept {
      const auto &mesh = object.mesh;
      MeshRenderOptions3D options{mesh.lighting, mesh.texture_mapping, mesh.double_sided, mesh.filter, mesh.vertex_colors};
      options.reflection = draw_reflection(object, draw);
      options.held_in_front = object.carried;
      return options;
    }
    // A rope's drawn segments use the options Rope3D carries, not any MeshRenderer3D
    // on the entity: segments are never textured, so mapping and filter keep the
    // defaults and vertex_colors stays true for the shipped prism's own normals.
    MeshRenderOptions3D rope_render_options(const Rope3D &rope) noexcept {
      return {rope.lighting, TextureMapping3D::Perspective, rope.double_sided, TextureFilter3D::Nearest, true};
    }
    // A primitive's texture after MeshRenderer3D's texture switch.
    Texture3D draw_texture(const Object3D &object, const Draw3D &draw) noexcept {
      if(!object.mesh.textured) return {};
      return object.named_texture ? object.named_texture : draw.texture;
    }
    // A primitive's material colour times the MeshRenderer3D tint, rounded per channel.
    Color3D draw_color(const Object3D &object, const Draw3D &draw) noexcept {
      return tinted(draw.color, object.mesh.r, object.mesh.g, object.mesh.b);
    }
    bool world_camera(const Object3D &object,Camera3DValue &value,bool rendering=false) noexcept {
      const auto &pose=rendering?object.render_transform:object.transform;
      const auto &world=rendering?object.render_world:object.world;
      if(to_camera3d_value(pose,object.camera,value)) return false;
      if(object.parent_object==scene_end) return true;
      auto forward=affine3d_vector(world,{0,0,-1});
      auto up=affine3d_vector(world,{0,1,0});
      const float length=std::hypot(forward.x,forward.y,forward.z);
      if(!std::isfinite(length) || length==0) return false;
      forward={forward.x/length,forward.y/length,forward.z/length};
      const float along=up.x*forward.x+up.y*forward.y+up.z*forward.z;
      up={up.x-forward.x*along,up.y-forward.y*along,up.z-forward.z*along};
      const float up_length=std::hypot(up.x,up.y,up.z);
      if(!std::isfinite(up_length) || up_length<=.000001f) return false;
      value.position={world.m[3],world.m[7],world.m[11]};
      value.target={value.position.x+forward.x,value.position.y+forward.y,value.position.z+forward.z};
      value.up={up.x/up_length,up.y/up_length,up.z/up_length};
      return true;
    }
    bool world_light(const Object3D &object,Light3DValue &value,bool rendering=false) noexcept {
      const auto &pose=rendering?object.render_transform:object.transform;
      const auto &world=rendering?object.render_world:object.world;
      if(to_light3d_value(pose,object.light,value)) return false;
      if(object.parent_object==scene_end) return true;
      value.position={world.m[3],world.m[7],world.m[11]};
      const auto direction=affine3d_vector(world,{0,0,-1});
      const float length=std::hypot(direction.x,direction.y,direction.z);
      if(!std::isfinite(length) || length==0) return false;
      value.direction={direction.x/length,direction.y/length,direction.z/length};
      return true;
    }

    bool same_transform(const Transform3D &a, const Transform3D &b) noexcept {
      return a.x==b.x && a.y==b.y && a.z==b.z && a.rotation_x==b.rotation_x && a.rotation_y==b.rotation_y &&
        a.rotation_z==b.rotation_z && a.rotation_w==b.rotation_w && a.scale_x==b.scale_x && a.scale_y==b.scale_y && a.scale_z==b.scale_z;
    }
    // Every poll compares whole components that are almost always equal, and small C libraries'
    // memcmp goes one byte at a time.
    inline bool same_bytes(const void *live, const void *cached, size_t size) noexcept {
      const auto *a = static_cast<const unsigned char *>(live), *b = static_cast<const unsigned char *>(cached);
      const auto difference = [&](size_t offset) {
        uint32_t x, y;
        std::memcpy(&x, a + offset, sizeof(x));
        std::memcpy(&y, b + offset, sizeof(y));
        return x ^ y;
      };
      size_t at = 0;
      for(; at + 16 <= size; at += 16)
        if(difference(at) | difference(at + 4) | difference(at + 8) | difference(at + 12)) return false;
      for(; at + 4 <= size; at += 4) if(difference(at)) return false;
      for(; at < size; ++at) if(a[at] != b[at]) return false;
      return true;
    }
    // Cached component copies were validated when stored, so byte-identical live values skip
    // revalidation. Padding or bytes after a string terminator only ever cause a harmless recheck.
    template<class T> bool changed(const T &live, const T &cached) noexcept {
      static_assert(std::is_trivially_copyable_v<T>, "cached component copies are compared bytewise");
      return !same_bytes(&live, &cached, sizeof(T));
    }
    bool same_velocity(const Velocity3D &a, const Velocity3D &b) noexcept {
      return a.x==b.x && a.y==b.y && a.z==b.z && a.angular_x==b.angular_x && a.angular_y==b.angular_y && a.angular_z==b.angular_z;
    }
    // Entity carries padding, so handle equality is field-by-field rather than bytewise;
    // memcmp could report a change from uninitialised padding alone.
    bool same_entity(const Entity &a, const Entity &b) noexcept {
      return a.index()==b.index() && a.generation()==b.generation();
    }
    bool same_zone3d(const Zone3D &a, const Zone3D &b) noexcept {
      return a.half_x == b.half_x && a.half_y == b.half_y && a.half_z == b.half_z && a.always_visible == b.always_visible;
    }
    bool same_portal(const Portal3D &a, const Portal3D &b) noexcept {
      return same_entity(a.zone_a,b.zone_a) && same_entity(a.zone_b,b.zone_b) &&
             a.width==b.width && a.height==b.height && a.open==b.open;
    }
    // Entity and padding-free scalars only, so a field-by-field test rather than memcmp: char
    // arrays past their terminator and struct padding would report changes that are not changes.
    bool same_animator(const Animator3D &a, const Animator3D &b) noexcept {
      return !std::strncmp(a.skeleton,b.skeleton,path_field_size) && !std::strncmp(a.animations,b.animations,path_field_size) &&
        !std::strncmp(a.clip,b.clip,string_field_size) && a.speed==b.speed && a.loop==b.loop && a.enabled==b.enabled &&
        a.fade_seconds==b.fade_seconds && !std::strncmp(a.upper_clip,b.upper_clip,string_field_size) &&
        !std::strncmp(a.upper_bone,b.upper_bone,string_field_size) && a.upper_speed==b.upper_speed && a.upper_loop==b.upper_loop;
    }
    // A change drops the overlaps the volume has recorded, so padding must never look like one: that
    // would report everything inside it as entering again.
    bool same_trigger(const TriggerVolume3D &a, const TriggerVolume3D &b) noexcept {
      return a.half_x==b.half_x && a.half_y==b.half_y && a.half_z==b.half_z &&
        a.collision_mask==b.collision_mask && a.enabled==b.enabled;
    }
    bool same_body(const RigidBody3D &a, const RigidBody3D &b) noexcept {
      return a.mode==b.mode && a.mass==b.mass && a.friction==b.friction && a.restitution==b.restitution &&
        a.linear_damping==b.linear_damping && a.angular_damping==b.angular_damping && a.gravity_scale==b.gravity_scale &&
        a.can_sleep==b.can_sleep && a.trigger==b.trigger && a.enabled==b.enabled;
    }
    bool same_collider(const Collider3D &a, const Collider3D &b) noexcept {
      return a.shape==b.shape && a.size_x==b.size_x && a.size_y==b.size_y && a.size_z==b.size_z &&
        a.radius==b.radius && a.half_height==b.half_height && a.offset_x==b.offset_x && a.offset_y==b.offset_y &&
        a.offset_z==b.offset_z && !std::strncmp(a.convex_mesh,b.convex_mesh,path_field_size);
    }
    bool nonzero_velocity(const Velocity3D &v) noexcept {
      return v.x!=0 || v.y!=0 || v.z!=0 || v.angular_x!=0 || v.angular_y!=0 || v.angular_z!=0;
    }
    bool hierarchy_values(Prepared3D &state) noexcept {
      if(state.hierarchy_dirty) {
        state.hierarchy.clear();
        state.hierarchy_parents.clear();
        std::fill(state.hierarchy_marks.begin(),state.hierarchy_marks.end(),0);
        for(size_t start=0;start<state.objects.size();++start) {
          if(state.hierarchy_marks[start]) continue;
          state.hierarchy_path.clear();
          size_t current=start;
          while(current!=scene_end && !state.hierarchy_marks[current]) {
            state.hierarchy_marks[current]=1;
            state.hierarchy_path.push_back(current);
            current=state.objects[current].parent_object;
          }
          if(current!=scene_end && state.hierarchy_marks[current]==1) return false;
          while(!state.hierarchy_path.empty()) {
            const auto index=state.hierarchy_path.back();state.hierarchy_path.pop_back();
            state.hierarchy_marks[index]=2;state.hierarchy.push_back(index);
            state.hierarchy_parents.push_back(state.objects[index].parent_object);
          }
        }
        state.hierarchy_dirty=false;
      }
      if(!state.transforms_dirty) return true;
      // World poses are about to be rebuilt, whether the cause was a live Transform3D edit, a
      // Motion3D step, a simulated body published back, or a re-aimed parent. Query volumes are
      // measured from those poses, so they are stale with them.
      state.collider_bounds_dirty=true;
      // Parents come first, so a mark set here reaches every descendant. A failure leaves the marks,
      // and the next refresh rebuilds all of these objects again.
      auto *stale=state.stale_poses.data();
      for(size_t at=0;at<state.hierarchy.size();++at) {
        const auto index=state.hierarchy[at];
        const auto parent=state.hierarchy_parents[at];
        if(!stale[index] && (parent==scene_end || !stale[parent])) continue;
        stale[index]=1;
        auto &object=state.objects[index];
        if(!object.alive) continue;
        Transform3DValue local;
        if(object.has_transform && to_transform3d_value(object.transform,local)) return false;
        if(parent!=scene_end && !state.objects[parent].alive) return false;
        object.world=parent==scene_end?affine3d(local):affine3d_multiply(state.objects[parent].world,affine3d(local));
        Affine3D inverse;
        if(!affine3d_inverse(object.world,inverse)) return false;
      }
      std::fill(state.stale_poses.begin(),state.stale_poses.end(),0);
      state.transforms_dirty=false;
      return true;
    }
    // A stamp no world pose can match, so the next refresh measures that collider. World poses are
    // validated finite before they reach the table, which is what makes NaN a safe "never measured".
    Affine3D unmeasured_stamp() noexcept {
      return Affine3D{NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN, NAN};
    }


    // Whether two world poses are the same matrix. Comparing twelve floats is far cheaper than
    // measuring a collider, which is the whole point of stamping the table by pose.
    bool same_affine(const Affine3D &a,const Affine3D &b) noexcept {
      for(size_t index=0;index<a.m.size();++index) if(a.m[index]!=b.m[index]) return false;
      return true;
    }
    // Bring the collider table up to date after the level's poses were rebuilt. A collider is
    // measured only when its pose changed since it was last measured, so a level with one moving door
    // pays for one measure rather than for every collider in it. Poses and authored shapes were
    // already validated when cached, so measuring cannot fail on scene data; a collider whose pose
    // cannot hold its shape (a sphere under shear, a hull whose mesh is missing) is marked invalid
    // and matches nothing, which is the same answer the solver gives for that collider.
    void refresh_collider_bounds(Prepared3D &state) noexcept {
      for(size_t slot=0;slot<state.colliders.size();++slot) {
        auto &volume=state.collider_volumes[slot];
        auto &pose=state.collider_poses[slot];
        auto &object=state.objects[state.colliders[slot]];
        if(!object.alive) {volume=ColliderVolume3D{};pose=unmeasured_stamp();continue;}
        // The table and the object disagree on which slot is theirs, which only a reload can undo.
        if(object.collider_slot!=slot) continue;
        if(same_affine(pose,object.world)) {
          // Measured from this exact pose already, so the answer cannot have changed; only the
          // category can have moved, and that is a live edit written straight onto the volume.
          volume.category=object.collider.category;
          continue;
        }
        ColliderVolume3D placed;
        if(object.convex_hull) {
          // The scratch buffer was sized at prepare to the widest hull the scene names, so measuring
          // a hull costs no allocation. A mesh vertex carries a normal and texture coordinates a
          // query does not use, so only positions are copied out.
          for(size_t vertex=0;vertex<object.convex_hull->vertices.size();++vertex)
            state.hull_points[vertex]=object.convex_hull->vertices[vertex].position;
          prepare_collider3d(object.collider,object.world,state.hull_points.data(),
                             object.convex_hull->vertices.size(),placed);
        } else {
          prepare_collider3d(object.collider,object.world,nullptr,0,placed);
        }
        volume=placed;
        pose=object.world;
      }
      for(size_t slot=0;slot<state.colliders.size();++slot) {
        const auto &measured=state.collider_volumes[slot];
        auto *bounds=&state.collider_aabbs[slot*6];
        bounds[0]=measured.bounds_low.x;bounds[1]=measured.bounds_low.y;bounds[2]=measured.bounds_low.z;
        bounds[3]=measured.bounds_high.x;bounds[4]=measured.bounds_high.y;bounds[5]=measured.bounds_high.z;
      }
      state.collider_bounds_dirty=false;
    }
    // The world-aligned box through a TriggerVolume3D's corners. A volume turned in the level is
    // measured by the box that holds it, which reports a little too much at the corners rather than
    // too little: a door that opens when the player is nearly through it is the forgiving direction.
    void trigger_bounds(const Object3D &object,float *low,float *high) noexcept {
      const auto along=affine3d_vector(object.world,{object.trigger.half_x,0,0});
      const auto across=affine3d_vector(object.world,{0,object.trigger.half_y,0});
      const auto deep=affine3d_vector(object.world,{0,0,object.trigger.half_z});
      // Half-extent along each world axis: the turned box's span is the sum of the three rotated
      // half-axes' absolute components, which is the standard AABB-of-a-rotated-box measure.
      const float ex=std::fabs(along.x)+std::fabs(across.x)+std::fabs(deep.x);
      const float ey=std::fabs(along.y)+std::fabs(across.y)+std::fabs(deep.y);
      const float ez=std::fabs(along.z)+std::fabs(across.z)+std::fabs(deep.z);
      const Vec3D centre{object.world.m[3],object.world.m[7],object.world.m[11]};
      low[0]=centre.x-ex;high[0]=centre.x+ex;
      low[1]=centre.y-ey;high[1]=centre.y+ey;
      low[2]=centre.z-ez;high[2]=centre.z+ez;
    }
    // The overlap pass for TriggerVolume3D, run inside the fixed step so an event is ordered with
    // the motion that caused it. One bit per object per trigger records the overlaps last seen, so
    // staying inside costs one compare and an unchanged step reports nothing at all. The bitset,
    // the slot table and the event buffer are sized when the scene is prepared: this allocates
    // nothing, and it walks the level's colliders rather than every object.
    void run_trigger_pass(Prepared3D &state) noexcept {
      state.trigger_events.clear();
      if(state.trigger_objects.empty()) return;
      const size_t words=state.contact_words;
      for(size_t slot=0;slot<state.trigger_objects.size();++slot) {
        const auto trigger_index=state.trigger_objects[slot];
        const auto &volume=state.objects[trigger_index];
        if(!volume.alive||!volume.trigger.enabled) continue;
        auto *contacts=&state.trigger_contacts[slot*words];
        const uint32_t mask=volume.trigger.collision_mask;
        float low[3],high[3];
        trigger_bounds(volume,low,high);
        for(size_t slot=0;slot<state.colliders.size();++slot) {
          const auto other=state.colliders[slot];
          if(other==trigger_index) continue;
          // The reject runs against the compact bounds first, so a collider that is nowhere near this
          // volume and was not recorded inside it last step is skipped without ever bringing that
          // volume's hundred-odd bytes into the cache. shape_overlaps_box3d repeats the same test for
          // callers outside the scene, so a pair rejected here cannot be inside.
          auto &word=contacts[other/64];
          const uint64_t bit=uint64_t(1)<<(other%64);
          const auto *bounds=&state.collider_aabbs[slot*6];
          const bool near=bounds[0]<=high[0]&&bounds[3]>=low[0]&&bounds[1]<=high[1]&&
            bounds[4]>=low[1]&&bounds[2]<=high[2]&&bounds[5]>=low[2];
          if(!near&&!bool(word&bit)) continue;
          const auto &measured=state.collider_volumes[slot];
          // An entity stops being inside the volume by being destroyed, by losing or invalidating its
          // collider, by moving its category out of the mask, or by walking out. All five end the
          // overlap the same way, and a destroyed entity's handle is still reported, which is why the
          // public event tells callers to recheck it with World::alive. A pair that walked out of the
          // bounds still has its recorded overlap cleared, which is the Exit.
          const bool inside=near&&measured.valid&&(mask&category_bit(measured.category))&&
            shape_overlaps_box3d(measured,{low[0],low[1],low[2]},{high[0],high[1],high[2]});
          if(inside==bool(word&bit)) continue;
          word=inside?word|bit:word&~bit;
          state.trigger_events.push_back({volume.entity,state.objects[other].entity,inside});
        }
      }
    }
    // A collider set filtered by category, and asked the capsule-movement question: sweep a sphere
    // and report the nearest touch. One callable answers the walk, the vertical probes and the
    // un-stick push, and it never touches the heap.
    struct LevelQuery3D {
      const Prepared3D &state;
      uint32_t mask=UINT32_MAX;
      size_t ignore=SIZE_MAX;
      // A second entity to skip. A camera rig needs both: the view is not stopped by its own collider,
      // and it is not stopped by the character it is meant to look at.
      size_t ignore2=SIZE_MAX;
      // Pass through colliders the query starts inside, such as a hit box around the one who asks.
      bool skip_surrounding=false;
      // Which object the nearest touch came from, so a caller can name the entity it hit. Mutable
      // because answering a query is a const operation on the level; the index is an out-parameter.
      mutable size_t hit_object=SIZE_MAX;
      bool operator()(Vec3D centre,Vec3D direction,float distance,float radius,ShapeContact3D &contact) const noexcept {
        if(!(distance>=0)) return false;
        float best=-1;
        ShapeContact3D found;
        // The box the query could possibly reach. Testing it against the compact bounds array rejects a
        // far collider without reading its measured volume, which on a 32 KB-L1 device is the whole
        // difference between walking 24 bytes a collider and walking over a hundred.
        const float reach=distance+radius;
        const float low_x=centre.x-reach, high_x=centre.x+reach;
        const float low_y=centre.y-reach, high_y=centre.y+reach;
        const float low_z=centre.z-reach, high_z=centre.z+reach;
        for(size_t slot=0;slot<state.colliders.size();++slot) {
          const auto index=state.colliders[slot];
          if(index==ignore||index==ignore2) continue;
          const auto *bounds=&state.collider_aabbs[slot*6];
          if(bounds[0]>high_x||bounds[3]<low_x||bounds[1]>high_y||
             bounds[4]<low_y||bounds[2]>high_z||bounds[5]<low_z) continue;
          const auto &volume=state.collider_volumes[slot];
          if(!volume.valid||!(mask&category_bit(volume.category))) continue;
          ShapeContact3D hit;
          if(!ray_collider3d(volume,centre,direction,distance,radius,hit)) continue;
          if(skip_surrounding&&hit.depth>0) continue;
          if(best<0||hit.distance<best) {best=hit.distance;found=hit;hit_object=index;}
        }
        if(best<0) return false;
        contact=found;
        return true;
      }
    };

    // What a falling body asks the level. A body is small and has twenty-odd joints, so the collider
    // table is walked once per step for the box around all of them, and each joint then tests only
    // the few colliders that box reaches.
    struct RagdollSurfaces3D {
      const Prepared3D &state;
      uint32_t mask;
      size_t ignore;
      static constexpr unsigned max_near = 48;
      uint32_t near[max_near] = {};
      unsigned near_count = 0;
      // More colliders around the body than the shortlist holds: every joint walks the whole table.
      bool crowded = false;

      bool reaches(size_t slot, Vec3D low, Vec3D high) const noexcept {
        const auto *bounds = &state.collider_aabbs[slot * 6];
        return !(bounds[0] > high.x || bounds[3] < low.x || bounds[1] > high.y || bounds[4] < low.y ||
                 bounds[2] > high.z || bounds[5] < low.z);
      }
      void begin(Vec3D low, Vec3D high) noexcept {
        near_count = 0;
        crowded = false;
        for(size_t slot = 0; slot < state.colliders.size(); ++slot) {
          if(!reaches(slot, low, high) || !usable(slot)) continue;
          if(near_count == max_near) { crowded = true; return; }
          near[near_count++] = uint32_t(slot);
        }
      }
      bool usable(size_t slot) const noexcept {
        const auto &volume = state.collider_volumes[slot];
        return volume.valid && (mask & category_bit(volume.category)) && state.colliders[slot] != ignore;
      }
      size_t count() const noexcept { return crowded ? state.colliders.size() : near_count; }
      size_t slot_at(size_t entry) const noexcept { return crowded ? entry : near[entry]; }

      unsigned touching(Vec3D centre, float radius, Ragdoll3DContact *contacts, unsigned capacity) const noexcept {
        const Vec3D low{centre.x - radius, centre.y - radius, centre.z - radius};
        const Vec3D high{centre.x + radius, centre.y + radius, centre.z + radius};
        unsigned found = 0;
        for(size_t entry = 0; entry < count(); ++entry) {
          const auto slot = slot_at(entry);
          if(!reaches(slot, low, high) || (crowded && !usable(slot))) continue;
          ShapeContact3D hit;
          if(!ray_collider3d(state.collider_volumes[slot], centre, {}, 0, radius, hit)) continue;
          const float offset = hit.normal.x * centre.x + hit.normal.y * centre.y + hit.normal.z * centre.z + hit.depth;
          // Tiles of one floor are one surface.
          bool known = false;
          for(unsigned index = 0; index < found && !known; ++index) {
            auto &other = contacts[index];
            if(other.normal.x * hit.normal.x + other.normal.y * hit.normal.y + other.normal.z * hit.normal.z < .999f) continue;
            other.offset = std::max(other.offset, offset);
            known = true;
          }
          if(!known && found < capacity) contacts[found++] = {hit.normal, offset};
        }
        return found;
      }
      bool sweep(Vec3D centre, Vec3D move, float radius, Ragdoll3DContact &contact) const noexcept {
        const float distance = std::sqrt(move.x * move.x + move.y * move.y + move.z * move.z);
        const Vec3D low{centre.x + std::min(move.x, 0.0f) - radius, centre.y + std::min(move.y, 0.0f) - radius,
                        centre.z + std::min(move.z, 0.0f) - radius};
        const Vec3D high{centre.x + std::max(move.x, 0.0f) + radius, centre.y + std::max(move.y, 0.0f) + radius,
                         centre.z + std::max(move.z, 0.0f) + radius};
        float best = -1;
        for(size_t entry = 0; entry < count(); ++entry) {
          const auto slot = slot_at(entry);
          if(!reaches(slot, low, high) || (crowded && !usable(slot))) continue;
          ShapeContact3D hit;
          // A collider the sphere already overlaps was reported by touching().
          if(!ray_collider3d(state.collider_volumes[slot], centre, move, distance, radius, hit) || hit.depth > 0 ||
             (best >= 0 && hit.distance >= best)) continue;
          best = hit.distance;
          const float along = distance > 0 ? hit.distance / distance : 0;
          contact = {hit.normal, hit.normal.x * (centre.x + move.x * along) + hit.normal.y * (centre.y + move.y * along) +
                                 hit.normal.z * (centre.z + move.z * along)};
        }
        return best >= 0;
      }
    };
    // Move every limp body by one fixed step. Runs after the step settled the colliders' poses.
    uint32_t step_ragdolls(Prepared3D &state) noexcept {
      uint32_t moving = 0;
      for(const auto &holder : state.rigs) {
        auto *slot = holder->ragdoll;
        if(!slot || slot->body.resting()) continue;
        const auto &object = state.objects[holder->object];
        if(!object.alive || !object.animator.enabled) continue;
        if(state.collider_bounds_dirty) refresh_collider_bounds(state);
        slot->body.step(step_seconds, RagdollSurfaces3D{state, slot->collision_mask, holder->object});
        slot->dirty = true;
        ++moving;
      }
      return moving;
    }
    // Aim the scene's camera rigs for one fixed step. Each one reads where its target ended up (after
    // motion and the solver, so a character driven by either is followed accurately), asks the query
    // side what is between the focus and the orbit point, and writes the camera's Transform3D - the
    // same way Motion3D writes poses, so the next render draws through the new view. The camera's own
    // entity and the followed character are both excluded from the wall test: the view is not stopped
    // by itself, and it is not stopped by the character it is meant to look at.
    void run_camera_rigs(Prepared3D &state) noexcept {
      for(const auto index:state.camera_rigs) {
        auto &camera_object=state.objects[index];
        if(!camera_object.alive||!camera_object.rig_view.enabled) continue;
        // An empty target in FirstPerson means the level has already pinned the camera to the player,
        // usually with Parent3D: the rig then only aims it, leaving the placement alone.
        uint32_t anchor_index=index;
        if(camera_object.rig_view.target) {
          if(camera_object.rig_target_object==scene_end) continue;
          anchor_index=camera_object.rig_target_object;
          if(!state.objects[anchor_index].alive) continue;
        }
        const auto &anchor=state.objects[anchor_index].world;
        const Vec3D feet{anchor.m[3],anchor.m[7],anchor.m[11]};
        // The camera's entity is skipped so a Collider3D on it (a pickup-shaped camera, say) is not a
        // wall; the followed character too, so an orbit does not snag on the character it orbits.
        LevelQuery3D query{state,UINT32_MAX,size_t(index),size_t(anchor_index)};
        CameraRigPose3D wanted;
        CameraRig3D rig=camera_object.rig_view;
        // A wall behind a flat camera hides nothing, and coming closer would only cut more away.
        if(camera_object.camera.projection==Projection3D::Flat) rig.collide_walls=false;
        if(!camera_rig_pose3d(rig,feet,query,wanted)) continue;
        const Vec3D goal=state.objects[index].rig_seeded
          ?camera_rig_smooth3d(state.objects[index].rig_eye,wanted.eye,camera_object.rig_view.smoothing,step_seconds)
          :wanted.eye;
        state.objects[index].rig_eye=goal;
        state.objects[index].rig_seeded=true;
        Transform3D next=camera_object.transform;
        next.x=goal.x;next.y=goal.y;next.z=goal.z;
        next.rotation_x=wanted.rotation_x;next.rotation_y=wanted.rotation_y;
        next.rotation_z=wanted.rotation_z;next.rotation_w=wanted.rotation_w;
        if(validate_transform3d(next)) continue;
        if(same_transform(next,camera_object.transform)) continue;
        camera_object.transform=next;
        if(state.runtime) {
          if(auto *transform=state.runtime->world().get<Transform3D>(camera_object.entity)) *transform=next;
        }
        state.pose_changed(camera_object);
      }
    }

    bool uniform_scale(const Vec3D &scale) noexcept {
      const float largest=std::max({scale.x,scale.y,scale.z});
      return std::fabs(scale.x-scale.y)<=largest*.00002f && std::fabs(scale.x-scale.z)<=largest*.00002f;
    }
    bool rigid_parent(const Prepared3D &state,const Object3D &object) noexcept {
      if(object.parent_object==scene_end) return true;
      Transform3DValue parent;
      return affine3d_to_trs(state.objects[object.parent_object].world,parent) && uniform_scale(parent.scale);
    }
    bool compound_parent(const Prepared3D &state,const Object3D &object) noexcept {
      for(auto parent=object.parent_object;parent!=scene_end;parent=state.objects[parent].parent_object)
        if(state.objects[parent].has_rigid_body && state.objects[parent].rigid_body.enabled && state.objects[parent].rigid_body.mode==PhysicsMode3D::Dynamic) return true;
      return false;
    }
    PhysicsPose3D physics_pose(const Transform3DValue &value) noexcept {
      return {value.position,value.rotation_x,value.rotation_y,value.rotation_z,value.rotation_w};
    }
    bool collider_description(Prepared3D &state,Object3D &object,PhysicsBodyDesc3D &body,
                              std::array<Vec3D,32> &points,const char *&reason,bool snapshot) {
      const auto &shape=object.collider;
      body.mode=object.has_rigid_body?object.rigid_body.mode:PhysicsMode3D::Static;
      body.shape=shape.shape;body.category=shape.category;body.mask=shape.mask;
      Transform3DValue pose;
      const bool trs=affine3d_to_trs(object.world,pose);
      if(compound_parent(state,object)) {reason="Physics bodies under dynamic bodies need Joint3D; compound body parenting is not supported";return false;}
      if(body.mode==PhysicsMode3D::Dynamic && !rigid_parent(state,object)) {
        reason="Dynamic RigidBody3D needs a rigid/uniform-scale parent; rotating physics cannot represent parent shear";return false;
      }
      if(!trs && (body.mode!=PhysicsMode3D::Static || (body.shape!=PhysicsShape3D::Box && body.shape!=PhysicsShape3D::Convex))) {
        reason="This collider cannot represent a sheared world transform; use a static box/convex collider";return false;
      }
      if(trs) {
        object.physics_scale=pose.scale;body.pose=physics_pose(pose);
        body.offset={shape.offset_x*pose.scale.x,shape.offset_y*pose.scale.y,shape.offset_z*pose.scale.z};
        body.size={shape.size_x*pose.scale.x,shape.size_y*pose.scale.y,shape.size_z*pose.scale.z};
        if((body.shape==PhysicsShape3D::Sphere || body.shape==PhysicsShape3D::Capsule || body.shape==PhysicsShape3D::Cylinder) && !uniform_scale(pose.scale)) {
          reason="Sphere/capsule/cylinder colliders require uniform world scale; nonuniform scale changes their geometry";return false;
        }
        body.radius=shape.radius*pose.scale.x;body.half_height=shape.half_height*pose.scale.y;
      } else {
        body.pose.position={object.world.m[3],object.world.m[7],object.world.m[11]};
        body.offset=affine3d_vector(object.world,{shape.offset_x,shape.offset_y,shape.offset_z});
      }
      if(body.shape==PhysicsShape3D::Box && !trs) {
        body.shape=PhysicsShape3D::Convex;body.convex_count=8;
        for(unsigned index=0;index<8;++index)
          points[index]=affine3d_vector(object.world,{(index&1? .5f:-.5f)*shape.size_x,(index&2? .5f:-.5f)*shape.size_y,(index&4? .5f:-.5f)*shape.size_z});
        body.convex_points=points.data();
      } else if(body.shape==PhysicsShape3D::Convex) {
        const auto mesh=state.cpu->assets->mesh3d(shape.convex_mesh);
        if(mesh->vertices.size()<4 || mesh->vertices.size()>points.size()) {
          reason="Exact convex Collider3D needs 4..32 mesh vertices; no implicit hull sampling is performed";return false;
        }
        retain_unique(state.cpu->meshes,mesh);body.convex_count=mesh->vertices.size();
        for(size_t index=0;index<body.convex_count;++index) {
          const auto vertex=mesh->vertices[index].position;
          points[index]=trs?Vec3D{vertex.x*pose.scale.x,vertex.y*pose.scale.y,vertex.z*pose.scale.z}:affine3d_vector(object.world,vertex);
        }
        body.convex_points=points.data();
      }
      const auto &rb=object.rigid_body;
      body.mass=rb.mass;body.friction=rb.friction;body.restitution=rb.restitution;body.linear_damping=rb.linear_damping;
      body.angular_damping=rb.angular_damping;body.gravity_scale=rb.gravity_scale;body.can_sleep=rb.can_sleep;body.trigger=object.has_rigid_body && rb.trigger;
      if(body.mode==PhysicsMode3D::Dynamic) {
        body.velocity={object.velocity.x,object.velocity.y,object.velocity.z};
        body.angular_velocity={object.velocity.angular_x,object.velocity.angular_y,object.velocity.angular_z};
      } else if(nonzero_velocity(object.velocity) && !snapshot) {
        reason="Velocity3D input is dynamic-only; use Motion3D targets for kinematic motion";return false;
      }
      return true;
    }
    bool prepare_physics(Prepared3D &state,const SceneDocument &doc,const Scene3DConfig &config,SceneError &error) {
      bool needed=false;
      for(const auto &object:state.objects)
        needed|=(object.has_collider && (!object.has_rigid_body || object.rigid_body.enabled)) ||
          (object.has_joint && object.joint.enabled) || (object.has_rope && object.rope.enabled) || (object.has_zone && object.zone.enabled);
      if(!needed) return true;
      if(config.physics.fixed_step!=step_seconds) return fail_scene(error,doc,nullptr,"Scene3D physics uses the engine's fixed update interval");
      PhysicsError3D failure;
      state.physics=Physics3D::create(config.physics,failure);
      if(!state.physics) return fail_scene(error,doc,nullptr,error_text(failure));
      for(auto &object:state.objects) {
        const auto &source=doc.objects()[object.document_index];
        if(object.has_collider && (!object.has_rigid_body || object.rigid_body.enabled)) {
          PhysicsBodyDesc3D body;
          std::array<Vec3D,32> points;
          const char *reason=nullptr;
          if(!collider_description(state,object,body,points,reason,doc.snapshot())) return fail_scene(error,doc,&source,reason);
          object.body_handle=state.physics->create_body(body,failure);
          if(!object.body_handle) return fail_scene(error,doc,&source,error_text(failure));
          object.published_transform=object.transform;object.published_velocity=object.velocity;
          object.physics_matrix=object.world;
          object.applied_body=object.rigid_body;object.applied_category=body.category;object.applied_mask=body.mask;
          object.published_parent=object.parent_object==scene_end?Affine3D{}:state.objects[object.parent_object].world;
        }
        if(object.has_rope && object.rope.enabled) {
          const auto &rope=object.rope;
          PhysicsRopeDesc3D description;
          description.start=affine3d_point(object.world,{rope.start_x,rope.start_y,rope.start_z});
          description.end=affine3d_point(object.world,{rope.end_x,rope.end_y,rope.end_z});
          description.segments=static_cast<uint16_t>(rope.segments);description.iterations=static_cast<uint16_t>(rope.iterations);
          description.fixed_start=rope.fixed_start;description.fixed_end=rope.fixed_end;
          description.air_damping=rope.air_damping;description.floor_height=rope.floor_height;
          description.floor_friction=rope.floor_friction;description.collision_friction=rope.collision_friction;
          object.rope_handle=state.physics->create_rope(description,failure);
          if(!object.rope_handle) return fail_scene(error,doc,&source,error_text(failure));
          object.applied_rope=rope;
        }
        if(object.has_zone && object.zone.enabled) {
          if(state.zones.size()==8) return fail_scene(error,doc,&source,"At most eight enabled BuoyancyZone3D components are supported");
          state.zones.push_back({{object.zone.min_x,object.zone.min_y,object.zone.min_z},
            {object.zone.max_x,object.zone.max_y,object.zone.max_z},object.zone.surface,object.zone.density,
            object.zone.linear_drag,object.zone.angular_drag});
        }
      }
      const auto body_for=[&](uint32_t document)->PhysicsBody3D {
        if(document>=state.document_objects.size()) return {};
        const auto index=state.document_objects[document];
        return index==scene_end?PhysicsBody3D{}:state.objects[index].body_handle;
      };
      for(auto &object:state.objects) {
        if(!object.has_joint || !object.joint.enabled) continue;
        const auto &joint=object.joint;
        PhysicsConstraintDesc3D description;
        description.kind=joint.kind;
        description.a=body_for(object.joint_a_document);description.b=body_for(object.joint_b_document);
        description.anchor_a={joint.anchor_a_x,joint.anchor_a_y,joint.anchor_a_z};
        description.anchor_b={joint.anchor_b_x,joint.anchor_b_y,joint.anchor_b_z};
        description.rest_length=joint.rest_length;description.frequency=joint.frequency;description.damping=joint.damping;
        object.joint_handle=state.physics->create_constraint(description,failure);
        if(!object.joint_handle) return fail_scene(error,doc,&doc.objects()[object.document_index],error_text(failure));
        object.applied_joint=description;
      }
      if(!state.physics->set_buoyancy_zones(state.zones.data(),state.zones.size(),failure))
        return fail_scene(error,doc,nullptr,error_text(failure));
      return true;
    }
    bool simulate_physics(Prepared3D &state,SceneError &error) {
      if(!state.physics || !state.runtime) return true;
      auto &world=state.runtime->world();
      PhysicsError3D failure;
      const auto fail=[&](const char *reason) {return detail::scene_error(error,{},0,reason);};
      const auto failed=[&] {return fail(error_text(failure));};
      for(auto &object:state.objects) {
        if(!object.alive || !object.body_handle) continue;
        const auto mode=object.has_rigid_body?object.rigid_body.mode:PhysicsMode3D::Static;
        Transform3DValue pose;
        if(!affine3d_to_trs(object.world,pose)) {
          if(mode!=PhysicsMode3D::Static) return fail("Rigid body world pose cannot contain shear");
          for(unsigned row=0;row<3;++row) for(unsigned column=0;column<3;++column)
            if(object.world.m[row*4+column]!=object.physics_matrix.m[row*4+column])
              return fail("Sheared collider geometry changed; reload to rebuild the convex collider");
          pose.position={object.world.m[3],object.world.m[7],object.world.m[11]};
        } else {
          const float largest=std::max({pose.scale.x,pose.scale.y,pose.scale.z});
          if(std::fabs(pose.scale.x-object.physics_scale.x)>largest*.00002f ||
             std::fabs(pose.scale.y-object.physics_scale.y)>largest*.00002f ||
             std::fabs(pose.scale.z-object.physics_scale.z)>largest*.00002f)
            return fail("Collider scale changed; reload to rebuild its physical dimensions");
        }
        if(compound_parent(state,object)) return fail("Use Joint3D rather than parenting a physics body under a dynamic body");
        if(mode==PhysicsMode3D::Dynamic && !rigid_parent(state,object))
          return fail("Dynamic RigidBody3D cannot rotate under a nonuniform/sheared parent");
        if(!same_body(object.rigid_body,object.applied_body)) {
          const auto &rb=object.rigid_body;
          if(!state.physics->set_properties(object.body_handle,mode,rb.mass,rb.friction,rb.restitution,rb.linear_damping,
              rb.angular_damping,rb.gravity_scale,rb.can_sleep,rb.trigger,failure)) return failed();
          object.applied_body=rb;
        }
        if(object.collider.category!=object.applied_category || object.collider.mask!=object.applied_mask) {
          if(!state.physics->set_filter(object.body_handle,object.collider.category,object.collider.mask,failure)) return failed();
          object.applied_category=object.collider.category;object.applied_mask=object.collider.mask;
        }
        const auto parent=object.parent_object==scene_end?Affine3D{}:state.objects[object.parent_object].world;
        if(!same_transform(object.transform,object.published_transform) || parent.m!=object.published_parent.m) {
          if(mode==PhysicsMode3D::Kinematic) {
            if(!state.physics->set_kinematic_target(object.body_handle,physics_pose(pose),failure)) return failed();
          } else if(!state.physics->set_pose(object.body_handle,physics_pose(pose),failure)) return failed();
        }
        if(!same_velocity(object.velocity,object.published_velocity)) {
          if(mode!=PhysicsMode3D::Dynamic && nonzero_velocity(object.velocity))
            return fail("Velocity3D edits are dynamic-only; move kinematic bodies using Transform3D/Motion3D targets");
          if(mode==PhysicsMode3D::Dynamic && !state.physics->set_velocity(object.body_handle,
              {object.velocity.x,object.velocity.y,object.velocity.z},
              {object.velocity.angular_x,object.velocity.angular_y,object.velocity.angular_z},failure)) return failed();
        }
      }
      const auto body_for=[&](uint32_t document)->PhysicsBody3D {
        if(document>=state.document_objects.size()) return {};
        const auto index=state.document_objects[document];
        return index==scene_end?PhysicsBody3D{}:state.objects[index].body_handle;
      };
      for(auto &object:state.objects) {
        if(!object.alive) continue;
        if(object.joint_handle) {
          const auto &joint=object.joint;
          PhysicsConstraintDesc3D description;
          description.kind=joint.kind;
          description.a=body_for(object.joint_a_document);description.b=body_for(object.joint_b_document);
          description.anchor_a={joint.anchor_a_x,joint.anchor_a_y,joint.anchor_a_z};
          description.anchor_b={joint.anchor_b_x,joint.anchor_b_y,joint.anchor_b_z};
          description.rest_length=joint.rest_length;description.frequency=joint.frequency;description.damping=joint.damping;description.enabled=joint.enabled;
          const auto &previous=object.applied_joint;
          const auto same_handle=[](PhysicsBody3D a,PhysicsBody3D b) {return a.value.owner==b.value.owner && a.value.slot==b.value.slot && a.value.generation==b.value.generation;};
          const bool unchanged=description.kind==previous.kind && same_handle(description.a,previous.a) && same_handle(description.b,previous.b) &&
            description.anchor_a.x==previous.anchor_a.x && description.anchor_a.y==previous.anchor_a.y && description.anchor_a.z==previous.anchor_a.z &&
            description.anchor_b.x==previous.anchor_b.x && description.anchor_b.y==previous.anchor_b.y && description.anchor_b.z==previous.anchor_b.z &&
            description.rest_length==previous.rest_length && description.frequency==previous.frequency && description.damping==previous.damping && description.enabled==previous.enabled;
          if(!unchanged) {
            if(!state.physics->set_constraint(object.joint_handle,description,failure)) return failed();
            object.applied_joint=description;
          }
        } else if(object.has_joint && object.joint.enabled) return fail("Enabling an unprepared Joint3D requires reload");
        if(object.rope_handle) {
          const auto &rope=object.rope;const auto &previous=object.applied_rope;
          if(rope.iterations!=previous.iterations || rope.air_damping!=previous.air_damping || rope.floor_height!=previous.floor_height ||
             rope.floor_friction!=previous.floor_friction || rope.collision_friction!=previous.collision_friction) {
            if(!state.physics->set_rope_properties(object.rope_handle,static_cast<uint16_t>(rope.iterations),rope.air_damping,
                rope.floor_height,rope.floor_friction,rope.collision_friction,failure)) return failed();
          }
          const Vec3D endpoints[]={affine3d_point(object.world,{rope.start_x,rope.start_y,rope.start_z}),
                                  affine3d_point(object.world,{rope.end_x,rope.end_y,rope.end_z})};
          const bool fixed[]={rope.fixed_start,rope.fixed_end};
          const uint16_t indices[]={0,static_cast<uint16_t>(rope.segments)};
          for(unsigned endpoint=0;endpoint<2;++endpoint) {
            PhysicsRopeNode3D node;
            if(!state.physics->rope_node(object.rope_handle,indices[endpoint],node,failure)) return failed();
            const auto position=fixed[endpoint]?endpoints[endpoint]:node.position;
            if((fixed[endpoint] || node.fixed!=fixed[endpoint]) &&
               !state.physics->set_rope_node(object.rope_handle,indices[endpoint],position,fixed[endpoint],failure)) return failed();
          }
          object.applied_rope=rope;
        }
      }
      bool zone_change=false;
      size_t zone_index=0;
      for(const auto &object:state.objects) if(object.alive && object.has_zone && object.zone.enabled) {
        PhysicsBuoyancyZone3D zone{{object.zone.min_x,object.zone.min_y,object.zone.min_z},
          {object.zone.max_x,object.zone.max_y,object.zone.max_z},object.zone.surface,object.zone.density,object.zone.linear_drag,object.zone.angular_drag};
        if(zone_index==8) return fail("At most eight enabled BuoyancyZone3D components are supported");
        if(zone_index>=state.zones.size()) {state.zones.push_back(zone);zone_change=true;}
        else {
          const auto &previous=state.zones[zone_index];
          if(zone.minimum.x!=previous.minimum.x || zone.minimum.y!=previous.minimum.y || zone.minimum.z!=previous.minimum.z ||
             zone.maximum.x!=previous.maximum.x || zone.maximum.y!=previous.maximum.y || zone.maximum.z!=previous.maximum.z ||
             zone.surface!=previous.surface || zone.density!=previous.density || zone.linear_drag!=previous.linear_drag || zone.angular_drag!=previous.angular_drag) {
            state.zones[zone_index]=zone;zone_change=true;
          }
        }
        ++zone_index;
      }
      if(zone_index!=state.zones.size()) {state.zones.resize(zone_index);zone_change=true;}
      if(zone_change && !state.physics->set_buoyancy_zones(state.zones.data(),state.zones.size(),failure)) return failed();
      if(!state.physics->update(step_seconds,failure)) return failed();
      for(const auto index:state.hierarchy) {
        auto &object=state.objects[index];
        if(!object.alive || !object.body_handle) continue;
        PhysicsBodyState3D body;
        if(!state.physics->body_state(object.body_handle,body,failure)) return failed();
        const auto mode=object.has_rigid_body?object.rigid_body.mode:PhysicsMode3D::Static;
        if(mode==PhysicsMode3D::Dynamic) {
          Transform3DValue pose{body.pose.position,body.pose.rotation_x,body.pose.rotation_y,body.pose.rotation_z,body.pose.rotation_w,object.physics_scale};
          auto local=affine3d(pose);
          if(object.parent_object!=scene_end) {
            Affine3D inverse;
            if(!affine3d_inverse(state.objects[object.parent_object].world,inverse)) return fail("Dynamic parent inverse is not representable");
            local=affine3d_multiply(inverse,local);
          }
          Transform3DValue converted;
          if(!affine3d_to_trs(local,converted)) return fail("Simulated body cannot be expressed as local Transform3D without shear");
          Transform3D next{converted.position.x,converted.position.y,converted.position.z,converted.rotation_x,converted.rotation_y,
            converted.rotation_z,converted.rotation_w,converted.scale.x,converted.scale.y,converted.scale.z};
          if(const auto *reason=validate_transform3d(next)) return fail(reason);
          if(auto *transform=world.get<Transform3D>(object.entity)) *transform=next;
          // A body at rest publishes the same pose again, and its world pose already follows from it.
          if(changed(next,object.transform)) {
            object.transform=next;object.world=affine3d(pose);
            state.pose_changed(object);
          }
        }
        object.published_transform=object.transform;
        object.published_parent=object.parent_object==scene_end?Affine3D{}:state.objects[object.parent_object].world;
        object.published_velocity={body.velocity.x,body.velocity.y,body.velocity.z,body.angular_velocity.x,body.angular_velocity.y,body.angular_velocity.z};
        object.velocity=object.published_velocity;
        if(auto *velocity=world.get<Velocity3D>(object.entity)) *velocity=object.velocity;
      }
      if(!hierarchy_values(state)) return fail("Simulated hierarchy transform is not representable");
      return true;
    }

    std::shared_ptr<const MeshAsset3D> rope_mesh_asset() {
      static const auto asset=[] {
        auto mesh=std::make_shared<MeshAsset3D>();
        mesh->vertices.reserve(26);mesh->primitives.resize(1);
        auto &indices=mesh->primitives.front().indices;indices.reserve(72);
        constexpr double turn=6.283185307179586;
        for(unsigned side=0;side<6;++side) {
          const float x=float(std::cos(side*turn/6)),z=float(std::sin(side*turn/6));
          mesh->vertices.push_back({{x,0,z},{x,0,z},float(side)/6,0});
          mesh->vertices.push_back({{x,1,z},{x,0,z},float(side)/6,1});
        }
        for(unsigned side=0;side<6;++side) {
          const unsigned next=(side+1)%6;
          indices.insert(indices.end(),{side*2,side*2+1,next*2,side*2+1,next*2+1,next*2});
        }
        for(unsigned cap=0;cap<2;++cap) {
          const unsigned center=static_cast<unsigned>(mesh->vertices.size());
          const float normal=cap?1.f:-1.f;
          mesh->vertices.push_back({{0,float(cap),0},{0,normal,0},.5f,.5f});
          for(unsigned side=0;side<6;++side) {
            const float x=float(std::cos(side*turn/6)),z=float(std::sin(side*turn/6));
            mesh->vertices.push_back({{x,float(cap),z},{0,normal,0},(x+1)*.5f,(z+1)*.5f});
          }
          for(unsigned side=0;side<6;++side) {
            const unsigned a=center+1+side,b=center+1+(side+1)%6;
            if(cap) indices.insert(indices.end(),{center,b,a});else indices.insert(indices.end(),{center,a,b});
          }
        }
        mesh->byte_cost=sizeof(MeshAsset3D)+mesh->vertices.capacity()*sizeof(Vertex3D)+
          sizeof(MeshPrimitive3D)+indices.capacity()*sizeof(uint32_t);
        return std::shared_ptr<const MeshAsset3D>(std::move(mesh));
      }();
      return asset;
    }
  }

  namespace {
    // Turn one asset weight, held in 256ths by the rig file, into the 0 to 1 the blend wants.
    // IEEE division of equal values is exact, so 255 becomes exactly 1.0f and 0 exactly 0.0f: a
    // fully weighted vertex keeps its rest position bit for bit, which is what lets a skinned mesh
    // with no animation draw identically to the same mesh drawn statically. Done at prepare rather
    // than per vertex, because a divide per vertex on a Cortex-A7 is not free.
    inline float skin_weight_01(uint8_t weight) noexcept { return float(weight) / 255.0f; }

    bool rigid_bind_supported(const SkeletonBone3D &bone) noexcept {
      if(!bone.has_inverse_bind) return true;
      // Bone TRS scales are positive. Only an authored inverse bind can make the palette
      // reflective, which the renderer's affine instance path does not accept.
      const auto &m = bone.inverse_bind.m;
      const auto v = [&](unsigned index) { return double(m[index]); };
      return v(0) * (v(5) * v(10) - v(6) * v(9)) - v(1) * (v(4) * v(10) - v(6) * v(8)) +
             v(2) * (v(4) * v(9) - v(5) * v(8)) > 0;
    }

    // Bytes a prepared rig holds. Split out so CpuResources::bytes() and the code that builds the rig
    // agree on one formula instead of restating it.
    size_t rig_cost(const SkinnedRig3D &rig) noexcept {
      size_t result = sizeof(SkinnedRig3D) + rig.targets.capacity() * sizeof(SkinnedRig3D::Target);
      for(const auto &target : rig.targets)
        result += target.gather.capacity() * sizeof(uint32_t) + target.weight.capacity() * sizeof(float) +
                  target.position.capacity() * sizeof(Vec3D) + target.normal.capacity() * sizeof(Vec3D);
      return result + rig.bones.capacity() * sizeof(SkeletonBone3D) + rig.palette.capacity() * sizeof(Affine3D);
    }

    // Bring a rig's player in line with its Animator3D: start the clips whose name changed and follow
    // speed and looping. `playing` is the component the player runs now, or null when the scene loads.
    // Nothing is disturbed when a name is wrong, so a character the game misnamed keeps playing what it
    // was. Returns what is wrong, or null.
    const char *follow_animator(SkinnedRig3D &rig, const Animator3D &wanted, const Animator3D *playing) noexcept {
      const auto renamed = [&](const char (Animator3D::*field)[string_field_size]) {
        return playing ? std::strncmp(wanted.*field, playing->*field, string_field_size) != 0 : *(wanted.*field) != 0;
      };
      const auto find = [&](const char *name, const AnimationClip3D *&clip) {
        clip = *name ? find_clip3d(*rig.animations, name) : nullptr;
        if(!clip) return !*name;
        // A track that drives a bone this skeleton does not have would index past the palette.
        for(const auto &track : clip->tracks) if(track.bone >= rig.bones.size()) return false;
        return true;
      };
      const bool new_body = renamed(&Animator3D::clip), new_upper = renamed(&Animator3D::upper_clip), new_bone = renamed(&Animator3D::upper_bone);
      const AnimationClip3D *body = nullptr, *upper = nullptr;
      if(new_body && !find(wanted.clip, body)) return "Animator3D clip is not one of the clips in the named .anim3d.json";
      if(new_upper && !find(wanted.upper_clip, upper)) return "Animator3D upper_clip is not one of the clips in the named .anim3d.json";
      int bone = -1;
      if(new_bone && *wanted.upper_bone) {
        const auto &names = rig.skeleton->bones;
        while(++bone < int(names.size()) && names[size_t(bone)].name != wanted.upper_bone) {}
        if(bone == int(names.size())) return "Animator3D upper_bone is not one of the bones in the named .skel.json";
      }
      // A limp body hides its clip, so there is nothing to fade from.
      const float fade = playing && !rig.ragdoll ? wanted.fade_seconds : 0;
      if(new_bone) rig.player.set_upper_body(bone);
      if(new_body) rig.player.play(AnimationPart3D::Body, body, {wanted.speed, wanted.loop, fade});
      if(new_upper) rig.player.play(AnimationPart3D::UpperBody, upper, {wanted.upper_speed, wanted.upper_loop, fade});
      rig.player.set_playback(AnimationPart3D::Body, wanted.speed, wanted.loop);
      rig.player.set_playback(AnimationPart3D::UpperBody, wanted.upper_speed, wanted.upper_loop);
      return nullptr;
    }
  }

  class Scene3DSession {
  public:
    explicit Scene3DSession(const Scene3DConfig &value) : config(value) {
      meshes.reserve(config.renderer.max_meshes);
      textures.reserve(config.renderer.max_textures);
    }
    Scene3DConfig config;
    std::unique_ptr<Renderer3D> renderer;
    std::vector<std::weak_ptr<GpuMesh>> meshes;
    std::vector<std::weak_ptr<GpuTexture>> textures;
    // Serialises renderer use between the simulation thread (prepare, finish, render, record's
    // texture uploads) and a Reprojection3D render thread (execute).
    thread_detail::Mutex mutex;
    // Counts published scenes, so a packet recorded before a load is never executed after it.
    uint64_t epoch = 1;
    // The render frame of a build whose screen has another size: render() crops (guard band) or
    // enlarges (output scale) it to a screen-sized target. `view_surface` is its centre, the part
    // that is shown. The surfaces wrap it once per session so render() never constructs
    // one per frame (its mipmaps vector alone costs an allocation on Debug STL builds).
    std::unique_ptr<uint16_t[]> frame;
    std::unique_ptr<blit::Surface> frame_surface, view_surface;

    bool ensure_frame(Error3D &error) {
      const int width = Renderer3D::render_width(), height = Renderer3D::render_height();
      if(frame || (width == Renderer3D::screen_width() && height == Renderer3D::screen_height())) return true;
      frame.reset(new(std::nothrow) uint16_t[size_t(width) * height]());
      if(!frame) { error = Error3D::OutOfMemory; return false; }
      const blit::Size view(Renderer3D::screen_width() / Renderer3D::output_scale(),
                            Renderer3D::screen_height() / Renderer3D::output_scale());
      uint16_t *const centre = frame.get() + size_t((height - view.h) / 2) * width + (width - view.w) / 2;
      frame_surface = std::make_unique<blit::Surface>(reinterpret_cast<uint8_t *>(frame.get()), blit::PixelFormat::RGB565,
                                                      blit::Size(width, height));
      view_surface = std::make_unique<blit::Surface>(reinterpret_cast<uint8_t *>(centre), blit::PixelFormat::RGB565, view);
      view_surface->row_stride = frame_surface->row_stride;
      return true;
    }

    bool ensure(Error3D &error) {
      if(renderer) { error = Error3D::None; return true; }
      renderer = Renderer3D::create(config.renderer, error);
      if(!renderer) return false;
      if(config.reuse_unchanged_bands && !renderer->set_band_reuse(true, error)) { renderer.reset(); return false; }
      if(!ensure_frame(error)) { renderer.reset(); return false; }
      return true;
    }
    void prune() {
      meshes.erase(std::remove_if(meshes.begin(), meshes.end(), [](const auto &value) { return value.expired(); }), meshes.end());
      textures.erase(std::remove_if(textures.begin(), textures.end(), [](const auto &value) { return value.expired(); }), textures.end());
    }
    std::shared_ptr<GpuMesh> mesh(std::shared_ptr<const MeshAsset3D> asset, size_t primitive, Error3D &error,
                                  bool scrollable=false, bool compact=false) {
      // A scrolling placement changes only its own UV range; ordinary placements still share geometry.
      if(!scrollable) for(const auto &weak : meshes) if(auto value = weak.lock())
        if(!value->scrollable && value->asset == asset && value->primitive == primitive && value->compact == compact) return value;
      if(meshes.size() >= config.renderer.max_meshes) { error = Error3D::CapacityExceeded; return {}; }
      auto value = std::make_shared<GpuMesh>();
      value->renderer = renderer.get(); value->asset = std::move(asset); value->primitive = primitive;
      value->scrollable = scrollable; value->compact = compact;
      const auto &source = *value->asset;
      if(compact) {
        // Rigid meshes are quantized once in rest space, not re-quantized in each posed space.
        CompactPrimitive3D packed;
        packed.pack(source, primitive);
        value->handle = renderer->create_mesh(packed.view(scrollable), error);
      } else {
        const auto &indices = source.primitives[primitive].indices;
        value->handle = renderer->create_mesh({source.vertices.data(), source.vertices.size(), indices.data(), indices.size(),
                                               source.colors.empty() ? nullptr : source.colors.data(), scrollable}, error);
      }
      if(!value->handle) return {};
      meshes.push_back(value);
      return value;
    }
    std::shared_ptr<GpuTexture> texture(std::shared_ptr<const TextureAsset3D> asset, Error3D &error) {
      if(!asset) return {};
      for(const auto &weak : textures) if(auto value = weak.lock()) if(value->asset == asset && !value->modified && value->look == ReflectionLook3D::None && value->sky_use == GpuTexture::SkyUse::None) return value;
      if(textures.size() >= config.renderer.max_textures) { error = Error3D::CapacityExceeded; return {}; }
      auto value = std::make_shared<GpuTexture>();
      value->renderer = renderer.get(); value->asset = std::move(asset);
      const auto &pixels = *value->asset;
      value->handle = renderer->create_texture({pixels.pixels.data(), pixels.width, pixels.height,
                                               pixels.alpha.empty() ? nullptr : pixels.alpha.data()}, error);
      if(!value->handle) return {};
      textures.push_back(value);
      return value;
    }
    // One GPU texture per sprite sheet or decal image. Both are RGB565+alpha planes, which is why
    // they share this entry point even though their CPU owners are different asset types.
    std::shared_ptr<GpuTexture> billboard_texture(const TexturePixels3D &pixels,
                                                std::shared_ptr<const SpriteAsset3D> sprite,
                                                std::shared_ptr<const DecalAsset3D> decal, Error3D &error) {
      for(const auto &weak : textures) if(auto value=weak.lock())
        if((sprite&&value->sprite==sprite)||(decal&&value->decal==decal)) return value;
      if(textures.size()>=config.renderer.max_textures) {error=Error3D::CapacityExceeded;return {};}
      auto value=std::make_shared<GpuTexture>();value->renderer=renderer.get();
      value->sprite=std::move(sprite);value->decal=std::move(decal);
      value->handle=renderer->create_texture({pixels.pixels.data(),pixels.width,pixels.height,pixels.alpha.data()},error);
      if(!value->handle) return {};
      textures.push_back(value);return value;
    }
    // An image a component names, once per scene; a retained snapshot's asset skips the file.
    // Throws ProjectAssetError for a missing or unusable image.
    static std::shared_ptr<const TextureAsset3D> named_image(Prepared3D &state, const CpuResources *previous, std::string_view name) {
      std::shared_ptr<const TextureAsset3D> asset;
      if(const auto found = state.cpu->texture_names.find(name); found != state.cpu->texture_names.end()) asset = found->second;
      else if(previous && previous->texture_names.count(name)) asset = previous->texture_names.find(name)->second;
      else asset = state.cpu->assets->texture3d(name);
      state.cpu->texture_names.emplace(std::string(name), asset);
      retain_unique(state.cpu->textures, asset);
      return asset;
    }
    // A picture to mirror. Built-in looks and images are shared by every view; each scene paints its own sky.
    std::shared_ptr<GpuTexture> reflection(Prepared3D &state, ReflectionLook3D look, std::shared_ptr<const TextureAsset3D> image, Error3D &error) {
      if(look != ReflectionLook3D::Picture) image.reset();
      for(const auto &value : state.reflections) if(value->look == look && value->asset == image) return value;
      std::shared_ptr<GpuTexture> result;
      if(look != ReflectionLook3D::Sky) for(const auto &weak : textures)
        if(auto value = weak.lock(); value && value->look == look && value->asset == image) result = value;
      if(!result) {
        if(textures.size() >= config.renderer.max_textures) { error = Error3D::CapacityExceeded; return {}; }
        result = std::make_shared<GpuTexture>();
        result->renderer = renderer.get(); result->asset = image; result->look = look;
        result->handle = look == ReflectionLook3D::Sky ? renderer->create_reflection(Sky3DValue{}, error) :
          image ? renderer->create_reflection(Texture3DView{image->pixels.data(), image->width, image->height}, error) :
          renderer->create_reflection(look, error);
        if(!result->handle) return {};
        textures.push_back(result);
      }
      state.reflections.push_back(result);
      return result;
    }
    // A painted sky or a cloud shape, shared by every view. Throws ProjectAssetError for an unusable image.
    std::shared_ptr<GpuTexture> sky_image(Prepared3D &state, const CpuResources *previous, std::string_view name, GpuTexture::SkyUse use,
                                          Error3D &error) {
      const bool picture = use == GpuTexture::SkyUse::Picture;
      const auto image = named_image(state, previous, name);
      if(picture && !effects::sky_picture_size(image->width, image->height))
        throw ProjectAssetError(name, "A Sky3D picture must be twice as wide as high, or four times as wide as high for only the part above the horizon, and at least 16 pixels wide.");
      std::shared_ptr<GpuTexture> result;
      for(const auto &weak : textures)
        if(auto value = weak.lock(); value && value->sky_use == use && value->asset == image) result = value;
      if(!result) {
        if(textures.size() >= config.renderer.max_textures) { error = Error3D::CapacityExceeded; return {}; }
        result = std::make_shared<GpuTexture>();
        result->renderer = renderer.get(); result->asset = image; result->sky_use = use;
        const Texture3DView pixels{image->pixels.data(), image->width, image->height};
        result->handle = picture ? renderer->create_sky_picture(pixels, result->sky, error) : renderer->create_cloud_shape(pixels, error);
        if(!result->handle) return {};
        textures.push_back(result);
      }
      retain_unique(state.sky_images, result);
      return result;
    }
    // Loads a texture MeshRenderer3D::texture may name, once per scene.
    std::shared_ptr<GpuTexture> named_texture(Prepared3D &state, const CpuResources *previous, std::string_view name, Error3D &error) {
      if(const auto found = state.texture_names.find(name); found != state.texture_names.end()) return found->second;
      auto value = texture(named_image(state, previous, name), error);
      if(!value) return {};
      retain_unique(state.textures, value);
      state.texture_names.emplace(std::string(name), value);
      return value;
    }
  };

  struct Scene3D::Impl {
    explicit Impl(std::shared_ptr<Scene3DSession> value) : session(std::move(value)) {
      // execute() runs on a render thread, which must not allocate.
      executed_instances.reserve(session->config.max_draws);
      executed_billboards.reserve(session->config.max_draws);
    }
    std::shared_ptr<Scene3DSession> session;
    std::unique_ptr<Prepared3D> active, staged;
    SceneError error{};
    Scene3DStats statistics{};
    uint32_t clock = 0, remainder = 0;
    bool clock_seeded = false;
    SceneTransformSampler3D render_sampler{};
    UpscaleFilter3D upscale_filter = UpscaleFilter3D::Nearest;
    // Handles execute() submits; used only under the session mutex.
    std::vector<Instance3D> executed_instances;
    std::vector<Billboard3D> executed_billboards;
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
    struct CpuProfile {
      profile_detail::Totals update_total, update_sync_before, update_motion, update_sync_after, update_physics, update_billboards;
      profile_detail::Totals update_rigs, skin_rigs, update_triggers, update_camera_rigs, update_ragdolls, update_particles;
      profile_detail::Totals render_values, render_sync, render_hierarchy;
      uint64_t fixed_steps=0, motion_rows=0, enabled_motions=0;
      ~CpuProfile() {
        if(!profile_detail::enabled() || (!update_total.calls && !render_values.calls)) return;
        std::fprintf(stderr,"blit3d-cpu: owner=Scene3D update_calls=%llu fixed_steps=%llu motion_rows=%llu enabled_motions=%llu\n",
          static_cast<unsigned long long>(update_total.calls),static_cast<unsigned long long>(fixed_steps),
          static_cast<unsigned long long>(motion_rows),static_cast<unsigned long long>(enabled_motions));
        update_total.report("Scene3D","update_total");
        update_sync_before.report("Scene3D","update_sync_before");
        update_motion.report("Scene3D","update_motion");
        update_sync_after.report("Scene3D","update_sync_after");
        update_physics.report("Scene3D","update_physics");
        update_triggers.report("Scene3D","update_triggers");
        update_camera_rigs.report("Scene3D","update_camera_rigs");
        update_billboards.report("Scene3D","update_billboards");
        update_rigs.report("Scene3D","update_rigs");
        skin_rigs.report("Scene3D","skin_rigs");
        update_ragdolls.report("Scene3D","update_ragdolls");
        update_particles.report("Scene3D","update_particles");
        render_values.report("Scene3D","render_values");
        render_sync.report("Scene3D","render_sync");
        render_hierarchy.report("Scene3D","render_hierarchy");
      }
    } cpu_profile;
#endif

    // Move every rig's clips and fades on by one fixed step. Cheap, and deliberately separate from the
    // blend: a rig with nothing to move never reaches the expensive half, which is what makes a frozen
    // character free rather than merely small.
    void advance_rigs(Prepared3D &state) noexcept {
      for(const auto &holder : state.rigs) {
        auto &rig = *holder;
        if(rig.broken || rig.ragdoll) continue;
        const auto &object = state.objects[rig.object];
        if(!object.alive || !object.has_animator || !object.animator.enabled) continue;
        rig.player.advance(step_seconds);
      }
    }
    // Turn a limp body back into the palette the skinning pass reads. The mesh is drawn through the
    // entity's own transform, so the body's world motion is taken back into the entity's space here.
    static bool ragdoll_palette(SkinnedRig3D &rig, const Affine3D &object_world) noexcept {
      Affine3D motion[skeleton3d_max_bones], inverse;
      if(!affine3d_inverse(object_world, inverse) || !rig.ragdoll->body.motion(motion)) return false;
      for(size_t bone = 0; bone < rig.bones.size(); ++bone) {
        const auto placed = affine3d_multiply(inverse, affine3d_multiply(motion[bone], rig.ragdoll->start[bone]));
        if(!affine3d_finite(placed)) return false;
        rig.palette[bone] = placed;
      }
      rig.ragdoll->written_world = object_world;
      rig.ragdoll->dirty = false;
      return true;
    }
    // Why a character asked to go limp is still standing; see Scene3D::ragdoll_problem().
    const char *ragdoll_problem = nullptr;
    enum class LetGo : uint8_t { Falling, NoFreeBody, Unusable };
    // Hand a rig that is not limp yet to a free body, in the pose its clip is in.
    static LetGo let_go(Prepared3D &state, SkinnedRig3D &rig, const Ragdoll3DSettings &settings) noexcept {
      if(rig.broken) return LetGo::Unusable;
      RagdollSlot3D *slot = nullptr;
      for(auto &candidate : state.ragdolls) if(!candidate.used) { slot = &candidate; break; }
      if(!slot) return LetGo::NoFreeBody;
      const auto &object = state.objects[rig.object];
      const size_t count = rig.bones.size();
      Affine3D world[skeleton3d_max_bones], previous[skeleton3d_max_bones], unused[skeleton3d_max_bones];
      // The body leaves with the speed of its limbs, which is the difference to the pose one step ago.
      // In the middle of a fade both poses are the blended ones.
      const bool moving = object.animator.enabled && rig.player.moved_in(step_seconds);
      if(moving && !rig.player.palette(object.world, unused, previous, step_seconds)) return LetGo::Unusable;
      if(!rig.player.palette(object.world, slot->start, world)) return LetGo::Unusable;
      Vec3D tips[skeleton3d_max_bones];
      float girths[skeleton3d_max_bones];
      measure_bones(rig, slot->start, world, tips, girths);
      Ragdoll3DPose pose;
      pose.bones = rig.bones.data();
      pose.bone_count = count;
      pose.world = world;
      pose.previous = moving ? previous : nullptr;
      pose.seconds = step_seconds;
      pose.tips = tips;
      pose.girths = girths;
      if(!slot->body.start(pose, settings)) return LetGo::Unusable;
      slot->collision_mask = settings.collision_mask;
      slot->dirty = slot->used = true;
      rig.ragdoll = slot;
      return LetGo::Falling;
    }
    static void take_back(SkinnedRig3D &rig) noexcept {
      rig.ragdoll->used = false;
      rig.ragdoll = nullptr;
      // The clip may stand exactly where it did, and the mesh still holds the body's pose.
      rig.written = false;
    }
    static LimpControl3D *find_limp_control(Prepared3D &state, uint32_t object) noexcept {
      for(auto &control : state.limp_controls) if(control.object == object) return &control;
      return nullptr;
    }
    // Code started or stopped the ragdoll: the component says so too, so the next step agrees with it.
    static void write_limp(Prepared3D &state, uint32_t object, bool limp) noexcept {
      auto *control = find_limp_control(state, object);
      if(!control) return;
      control->value.limp = limp;
      if(auto *live = state.runtime->world().get<Ragdoll3D>(state.objects[object].entity)) live->limp = limp;
    }
    // Drop and stand up the characters whose Ragdoll3D::limp disagrees with what they are doing.
    void follow_limp(Prepared3D &state) noexcept {
      ragdoll_problem = nullptr;
      for(auto &control : state.limp_controls) {
        const auto &object = state.objects[control.object];
        if(!object.alive || control.value.limp == (object.rig->ragdoll != nullptr)) continue;
        if(!control.value.limp) { take_back(*object.rig); continue; }
        const auto result = control.failed ? LetGo::Unusable : let_go(state, *object.rig, ragdoll_settings(control.value));
        if(result == LetGo::Falling) continue;
        control.failed = result == LetGo::Unusable;
        ragdoll_problem = control.failed
          ? "A Ragdoll3D is limp, but its skeleton cannot fall; the character keeps animating"
          : "A Ragdoll3D is limp, but every ragdoll body is in use (Scene3DConfig::max_ragdolls); "
            "the character keeps animating and falls when one is free";
      }
    }
    // Start a ragdoll from code. `tuned` takes the fall from the entity's Ragdoll3D and only the hit
    // from `settings`.
    bool start_ragdoll(Entity entity, Ragdoll3DSettings settings, bool tuned) noexcept {
      Error3D ignored;
      if(!active || !entity || !query_ready(*active, ignored)) return false;
      auto *rig = find_rig(*active, entity);
      if(!rig || rig->ragdoll) return false;
      if(tuned) {
        const auto *control = find_limp_control(*active, rig->object);
        settings = ragdoll_settings(control ? control->value : Ragdoll3D{}, settings);
      }
      if(let_go(*active, *rig, settings) != LetGo::Falling) return false;
      write_limp(*active, rig->object, true);
      return true;
    }
    static SkinnedRig3D *find_rig(const Prepared3D &state, Entity entity) noexcept {
      for(const auto &rig : state.rigs) {
        const auto &object = state.objects[rig->object];
        if(object.alive && same_entity(object.entity, entity)) return rig.get();
      }
      return nullptr;
    }
    // How far the skin reaches along each bone and how thick it is there, from the vertices that
    // follow that bone most. Measured when a body is let go rather than at prepare: most characters
    // never fall, and one pass over a few hundred vertices is shorter than a frame's skinning.
    static void measure_bones(const SkinnedRig3D &rig, const Affine3D *palette, const Affine3D *world,
                              Vec3D *tips, float *girths) noexcept {
      Vec3D sum[skeleton3d_max_bones] = {};
      float reach[skeleton3d_max_bones] = {}, width[skeleton3d_max_bones] = {};
      uint32_t count[skeleton3d_max_bones] = {};
      const auto offset = [&](size_t vertex, unsigned bone) {
        const auto at = affine3d_point(palette[bone], rig.asset->vertices[vertex].position);
        return Vec3D{at.x - world[bone].m[3], at.y - world[bone].m[7], at.z - world[bone].m[11]};
      };
      for(size_t vertex = 0; vertex < rig.asset->skin.size(); ++vertex) {
        const unsigned bone = rig.asset->skin[vertex].bones[0];
        const auto at = offset(vertex, bone);
        sum[bone] = {sum[bone].x + at.x, sum[bone].y + at.y, sum[bone].z + at.z};
        ++count[bone];
      }
      for(size_t bone = 0; bone < rig.bones.size(); ++bone) if(!vec3d_normalize(sum[bone])) sum[bone] = {};
      for(size_t vertex = 0; vertex < rig.asset->skin.size(); ++vertex) {
        const unsigned bone = rig.asset->skin[vertex].bones[0];
        const auto at = offset(vertex, bone);
        const float along = at.x * sum[bone].x + at.y * sum[bone].y + at.z * sum[bone].z;
        reach[bone] = std::max(reach[bone], along);
        width[bone] += std::sqrt(std::max(at.x * at.x + at.y * at.y + at.z * at.z - along * along, 0.0f));
      }
      for(size_t bone = 0; bone < rig.bones.size(); ++bone) {
        girths[bone] = count[bone] ? width[bone] / float(count[bone]) : 0;
        // The collision sphere sits inside the far end of the skin rather than on it.
        const float length = reach[bone] * .85f;
        tips[bone] = {world[bone].m[3] + sum[bone].x * length, world[bone].m[7] + sum[bone].y * length,
                      world[bone].m[11] + sum[bone].z * length};
      }
    }
    static bool pose_pending(const SkinnedRig3D &rig, const Object3D &object) noexcept {
      if(rig.ragdoll) return rig.ragdoll->dirty || !same_affine(rig.ragdoll->written_world, object.world);
      return !rig.written || rig.player.version() != rig.written_version;
    }
    // The skinning pass: for each rig whose pose has actually moved, resolve its keyed bones, rebuild
    // the bone palette, publish the pose of rigid targets and rewrite only the dynamic meshes.
    // Buffers were sized at prepare, and a step that moves nothing (a paused clip, a non-looping
    // clip past its end, an enabled=false component, or a frame with no fixed steps) writes nothing.
    //
    // The measured cost is 772 ns per skinned vertex at 1 GHz, so the number of skinned vertices is
    // the budget and max_skinned_vertices is what holds a scene to it (docs/3DPerformance.md).
    //
    // The caller holds the session mutex: this writes renderer mesh storage, and a Reprojection3D
    // render thread rasterising the same mesh on the other side of that mutex would otherwise read
    static bool rig_pending(const Prepared3D &state, const SkinnedRig3D &rig, bool only_visible) noexcept {
      if(rig.broken) return false;
      const auto &object = state.objects[rig.object];
      if(!object.alive || !object.has_animator || !object.animator.enabled) return false;
      if(only_visible && (!object.mesh.visible || !submitted(state, rig.object))) return false;
      return pose_pending(rig, object);
    }
    static bool has_pending_rigs(const Prepared3D &state, bool only_visible, bool &needs_skin_lock) noexcept {
      bool any = false;
      needs_skin_lock = false;
      for(const auto &holder : state.rigs) {
        const auto &rig = *holder;
        if(!rig_pending(state, rig, only_visible)) continue;
        any = true;
        if(!needs_skin_lock) {
          for(const auto &target : rig.targets)
            if(target.rigid_bone == SkinnedRig3D::no_rigid_bone) { needs_skin_lock = true; break; }
        }
      }
      return any;
    }
    // a shape mid-rewrite.
    void write_rigs(Prepared3D &state, bool only_visible = true) noexcept {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
      profile_detail::Scope skin_profile(cpu_profile.skin_rigs);
#endif
      state.skinned_vertices = 0;
      for(const auto &holder : state.rigs) {
        auto &rig = *holder;
        if(rig.broken) continue;
        const auto &object = state.objects[rig.object];
        if(!object.alive || !object.has_animator || !object.animator.enabled) { rig.vertices = 0; continue; }
        if(only_visible && (!object.mesh.visible || !submitted(state, rig.object))) { rig.vertices = 0; continue; }
        if(!pose_pending(rig, object)) { rig.vertices = 0; continue; }
        // The root pose is the identity on purpose: each primitive is drawn through a renderer
        // instance whose transform already places the character, so folding the entity's pose in
        // here too would transform every vertex twice.
        const Affine3D root;
        if(rig.ragdoll ? !ragdoll_palette(rig, object.world) : !rig.player.palette(root, rig.palette.data())) {
          rig.broken = true;
          continue;
        }
        uint32_t blended = 0;
        for(auto &target : rig.targets) {
          if(target.rigid_bone != SkinnedRig3D::no_rigid_bone) {
            target.rigid_pose = rig.palette[target.rigid_bone];
            continue;
          }
          for(size_t slot = 0; slot < target.gather.size(); ++slot) {
            const auto &rest = rig.asset->vertices[target.gather[slot]];
            const auto &row = rig.asset->skin[target.gather[slot]];
            skin_vertex3d(rig.palette.data(), row.bones[0], row.bones[1], target.weight[slot],
                          rest.position, rest.normal, target.position[slot], target.normal[slot]);
          }
          Error3D resource_error = Error3D::None;
          if(!rig.renderer->update_dynamic_mesh(target.mesh, target.position.data(), target.normal.data(),
                                                target.gather.size(), resource_error)) {
            // The renderer refused this primitive's new shape and left it as it was, so only this rig
            // stops; the rest of the cast keeps animating. Reachable only if the renderer ran out of
            // room to re-derive a chunk's bounds, which prepare's own budget check tried to prevent.
            rig.broken = true;
            detail::scene_error(error, {}, 0, error_text(resource_error));
            break;
          }
          blended += uint32_t(target.gather.size());
        }
        if(rig.broken) continue;
        rig.vertices = blended;
        rig.written = true;
        rig.written_version = rig.player.version();
        state.skinned_vertices += blended;
      }
    }

    bool invalid_scene(const char *message,Error3D code,Error3D &output) {
      statistics.refresh_required=code==Error3D::InvalidHandle;
      detail::scene_error(error,{},0,message);output=code;return false;
    }
    // Copy a validated live pose that differs from the object's.
    static void follow_transform(Prepared3D &state,Object3D &object,const Transform3D &live) noexcept {
      object.transform=live;state.pose_changed(object);
      // A moved room moves its box, so the rooms' boxes and the props inside them are
      // recomputed. A prop that merely walks between rooms keeps its bucket: an author
      // who wants it to travel with a room pins it with ZoneMember3D, because placement
      // is measured once at load and re-measured only when the graph or a box changes.
      if(object.has_visibility_zone) state.zone_buckets_dirty=true;
    }
    // Whether an object's components, other than its Transform3D, still hold what its last full
    // check accepted. Only valid while the World's structure is the one `polled` was gathered from.
    static bool components_settled(const Prepared3D &state,const ObjectPoll &poll) noexcept {
      if(!poll.settled) return false;
      const auto *component=state.polled.data()+poll.first;
      for(const auto *end=component+poll.count;component!=end;++component)
        if(!same_bytes(component->live,component->cached,component->size)) return false;
      return true;
    }
    // Find every component the next polls compare. prepare() reserved the room.
    static void gather_polled(Prepared3D &state,const World &world) noexcept {
      state.polled.clear();
      for(size_t index=0;index<state.objects.size();++index) {
        auto &object=state.objects[index];
        auto &poll=state.polls[index];
        poll.transform=nullptr;poll.first=uint32_t(state.polled.size());poll.count=0;
        if(!object.alive) continue;
        if(object.has_transform) poll.transform=world.component_pool<Transform3D>()->get(object.entity);
        static_assert(sizeof(Parent3D)==sizeof(Entity),"Parent3D is compared with Object3D::parent_entity");
        if(object.has_parent)
          state.polled.push_back({world.component_pool<Parent3D>()->get(object.entity),&object.parent_entity,sizeof(Entity)});
        each_component(object,[&](bool prepared,const auto &cached) {
          using Component=std::decay_t<decltype(cached)>;
          if(prepared) state.polled.push_back({world.component_pool<Component>()->get(object.entity),&cached,sizeof(Component)});
        });
        poll.count=uint32_t(state.polled.size())-poll.first;
      }
    }
    // Follow the poses the Motion3D loop wrote. Nothing else can have changed since the full poll
    // that the same step began with.
    bool motion_values(Prepared3D &state,Error3D &render_error) {
      const auto &world=state.runtime->world();
      for(const auto index:state.motion_objects) {
        auto &object=state.objects[index];
        const auto *live=object.alive?world.get<Transform3D>(object.entity):nullptr;
        if(live && !same_transform(*live,object.transform)) follow_transform(state,object,*live);
      }
      return hierarchy_values(state) ||
        invalid_scene("Parent3D hierarchy has a cycle, dead parent or unrepresentable transform",Error3D::InvalidTransform,render_error);
    }
    bool runtime_values(Prepared3D &state, Error3D &render_error) {
      const auto invalid=[&](const char *message,Error3D code=Error3D::InvalidHandle) {
        return invalid_scene(message,code,render_error);
      };
      if(!state.runtime) {
        if(!hierarchy_values(state)) return invalid("Parent3D hierarchy has a cycle or unrepresentable transform",Error3D::InvalidTransform);
        return true;
      }
      auto &world=state.runtime->world();
      const bool same_structure=state.structure_version==world.structure_version();
      bool changed_emitters=false,changed_effects=false;
      const auto *transforms=world.component_pool<Transform3D>();
      const auto *parents=world.component_pool<Parent3D>();
      const auto *meshes=world.component_pool<MeshRenderer3D>();
      const auto *cameras=world.component_pool<Camera3D>();
      const auto *lights=world.component_pool<Light3D>();
      const auto *motions=world.component_pool<Motion3D>();
      const auto *bodies=world.component_pool<RigidBody3D>();
      const auto *colliders=world.component_pool<Collider3D>();
      const auto *velocities=world.component_pool<Velocity3D>();
      const auto *joints=world.component_pool<Joint3D>();
      const auto *ropes=world.component_pool<Rope3D>();
      const auto *zones=world.component_pool<BuoyancyZone3D>();
      const auto *sprites=world.component_pool<Sprite3D>();
      const auto *uis=world.component_pool<Ui3D>();
      const auto *visibility_zones=world.component_pool<Zone3D>();
      const auto *portals=world.component_pool<Portal3D>();
      const auto *memberships=world.component_pool<ZoneMember3D>();
      const auto *lods=world.component_pool<Lod3D>();
      const auto *decals=world.component_pool<Decal3D>();
      const auto *uv_scrolls=world.component_pool<UvScroll3D>();
      const auto *post_effects=world.component_pool<PostFx3D>();
      const auto *emitters=world.component_pool<AudioEmitter3D>();
      const auto *audio_zones=world.component_pool<AudioZone3D>();
      const auto *animators=world.component_pool<Animator3D>();
      const auto *controllers=world.component_pool<CharacterController3D>();
      const auto *triggers=world.component_pool<TriggerVolume3D>();
      const auto *rig_views=world.component_pool<CameraRig3D>();
      const auto fetch=[&](const auto *pool,bool expected,Entity entity) {
        return pool && (!same_structure || expected) ? pool->get(entity) : nullptr;
      };
      const auto locate=[&](Entity entity)->uint32_t {
        if(!entity) return scene_end;
        for(uint32_t index=0;index<state.objects.size();++index)
          if(state.objects[index].entity.index()==entity.index() && state.objects[index].entity.generation()==entity.generation() && world.alive(entity)) return index;
        return scene_end;
      };
      auto *next_poll=state.polls.data();
      for(auto &object:state.objects) {
        auto &poll=*next_poll++;
        // Games write component memory directly, so every poll reads all of it. An object whose
        // components did not change passes here; any difference goes through the full check below.
        if(same_structure && components_settled(state,poll)) {
          if(!poll.transform || same_transform(*poll.transform,object.transform)) continue;
          if(const char *reason=validate_transform3d(*poll.transform)) return invalid(reason,Error3D::InvalidTransform);
          follow_transform(state,object,*poll.transform);
          continue;
        }
        poll.settled=false;
        if(!same_structure) {
          const bool alive=world.alive(object.entity);
          if(alive!=object.alive) {object.alive=alive;state.pose_changed(object);}
        }
        if(!object.alive) {
          if(!same_structure && (object.body_handle || object.joint_handle || object.rope_handle))
            return invalid("Destroyed physics entity needs reload/restore to remove its prepared simulation resources");
          // A rig holds renderer handles, so losing the entity that carried it is a restructure:
          // reload, which retires the whole prepared scene, rather than releasing one mesh under a
          // draw that still points at it.
          if(!same_structure && object.rig)
            return invalid("Destroyed skinned entity needs reload/restore to release its prepared rig");
          continue;
        }
        const auto *transform=fetch(transforms,object.has_transform,object.entity);
        const auto *parent=fetch(parents,object.has_parent,object.entity);
        const auto *mesh=fetch(meshes,object.has_mesh,object.entity);
        const auto *camera=fetch(cameras,object.has_camera,object.entity);
        const auto *light=fetch(lights,object.has_light,object.entity);
        const auto *motion=fetch(motions,object.has_motion,object.entity);
        const auto *body=fetch(bodies,object.has_rigid_body,object.entity);
        const auto *collider=fetch(colliders,object.has_collider,object.entity);
        const auto *velocity=fetch(velocities,object.has_velocity,object.entity);
        const auto *joint=fetch(joints,object.has_joint,object.entity);
        const auto *rope=fetch(ropes,object.has_rope,object.entity);
        const auto *zone=fetch(zones,object.has_zone,object.entity);
        const auto *sprite=fetch(sprites,object.has_sprite,object.entity);
        const auto *ui=fetch(uis,object.has_ui,object.entity);
        const auto *visibility_zone=fetch(visibility_zones,object.has_visibility_zone,object.entity);
        const auto *portal=fetch(portals,object.has_portal,object.entity);
        const auto *membership=fetch(memberships,object.has_membership,object.entity);
        const auto *lod=fetch(lods,object.has_lod,object.entity);
        const auto *animator=fetch(animators,object.has_animator,object.entity);
        const auto *controller=fetch(controllers,object.has_controller,object.entity);
        const auto *trigger=fetch(triggers,object.has_trigger,object.entity);
        const auto *rig_view=fetch(rig_views,object.has_rig_view,object.entity);
        const auto *decal=fetch(decals,object.has_decal,object.entity);
        const auto *uv_scroll=fetch(uv_scrolls,object.has_uv_scroll,object.entity);
        const auto *post_fx=fetch(post_effects,object.has_post_fx,object.entity);
        const auto *emitter=fetch(emitters,object.has_emitter,object.entity);
        const auto *audio_zone=fetch(audio_zones,object.has_audio_zone,object.entity);
        if((!same_structure &&
            (bool(transform)!=object.has_transform || bool(parent)!=object.has_parent || bool(mesh)!=object.has_mesh ||
             bool(camera)!=object.has_camera || bool(light)!=object.has_light || bool(motion)!=object.has_motion ||
             bool(body)!=object.has_rigid_body || bool(collider)!=object.has_collider || bool(velocity)!=object.has_velocity ||
             bool(joint)!=object.has_joint || bool(rope)!=object.has_rope || bool(zone)!=object.has_zone ||
             bool(sprite)!=object.has_sprite || bool(ui)!=object.has_ui ||
             bool(visibility_zone)!=object.has_visibility_zone || bool(portal)!=object.has_portal ||
             bool(membership)!=object.has_membership || bool(lod)!=object.has_lod ||
             bool(animator)!=object.has_animator || bool(controller)!=object.has_controller ||
             bool(trigger)!=object.has_trigger || bool(rig_view)!=object.has_rig_view ||
             bool(decal)!=object.has_decal || bool(uv_scroll)!=object.has_uv_scroll || bool(post_fx)!=object.has_post_fx ||
             bool(emitter)!=object.has_emitter || bool(audio_zone)!=object.has_audio_zone)) ||
           (collider && !same_collider(*collider,object.collider)) ||
           (body && body->enabled!=object.rigid_body.enabled) ||
           (rope && (rope->segments!=object.rope.segments || rope->enabled!=object.rope.enabled)))
          return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
        // Validate before caching: a cached value is trusted on every later poll.
        if(transform && !same_transform(*transform,object.transform)) {
          if(const char *reason=validate_transform3d(*transform)) return invalid(reason,Error3D::InvalidTransform);
          follow_transform(state,object,*transform);
        }
        if(parent && (parent->parent.index()!=object.parent_entity.index() || parent->parent.generation()!=object.parent_entity.generation() ||
                      (parent->parent && !world.alive(parent->parent)))) {
          const auto index=locate(parent->parent);
          if(parent->parent && (index==scene_end || !state.objects[index].has_transform))
            return invalid("Parent3D needs a live prepared Transform3D target",Error3D::InvalidTransform);
          object.parent_object=index;object.parent_entity=parent->parent;state.hierarchy_dirty=state.carried_dirty=true;
          state.pose_changed(object);
        }
        if(mesh && changed(*mesh,object.mesh)) {
          if(std::strncmp(mesh->mesh,object.mesh.mesh,path_field_size) || std::strncmp(mesh->material,object.mesh.material,path_field_size))
            return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
          if(const auto *reason=validate_mesh_renderer3d(*mesh)) return invalid(reason,Error3D::InvalidRenderOptions);
          // Only the fields the renderer's per-instance options and shadow flag read.
          // A cached value was validated when stored, so the comparison below is enough.
          if(mesh->lighting!=object.mesh.lighting || mesh->texture_mapping!=object.mesh.texture_mapping ||
             mesh->double_sided!=object.mesh.double_sided || mesh->filter!=object.mesh.filter ||
             mesh->vertex_colors!=object.mesh.vertex_colors || mesh->cast_shadows!=object.mesh.cast_shadows)
            ++object.options_version;
          if(mesh->held_in_front!=object.mesh.held_in_front) state.carried_dirty=true;
          if(mesh->r!=object.mesh.r || mesh->g!=object.mesh.g || mesh->b!=object.mesh.b || mesh->textured!=object.mesh.textured ||
             std::strncmp(mesh->texture,object.mesh.texture,path_field_size)) {
            // Switching only finds a texture the scene already loaded; it never reads or decodes a file here.
            Texture3D named{};
            if(*mesh->texture) {
              const auto found=state.texture_names.find(path_text(mesh->texture));
              if(found==state.texture_names.end())
                return invalid("MeshRenderer3D texture is not loaded; name it in the scene or call Scene3D::preload_texture first",Error3D::InvalidTexture);
              named=found->second->handle;
            }
            object.named_texture=named;++object.material_version;
          }
          if(mesh->reflection!=object.mesh.reflection || mesh->reflection_strength!=object.mesh.reflection_strength ||
             mesh->reflection_r!=object.mesh.reflection_r || mesh->reflection_g!=object.mesh.reflection_g || mesh->reflection_b!=object.mesh.reflection_b ||
             std::strncmp(mesh->reflection_picture,object.mesh.reflection_picture,path_field_size)) {
            const auto *loaded=Impl::loaded_reflection(state,*mesh);
            if(!loaded && mesh->reflection>ReflectionLook3D::None)
              return invalid("MeshRenderer3D reflection is not loaded; call Scene3D::preload_reflection first",Error3D::InvalidTexture);
            object.reflection=loaded?loaded->handle:Texture3D{};++object.options_version;
          }
          std::memcpy(&object.mesh,mesh,sizeof(*mesh));
        }
        if(camera) object.camera=*camera;
        if(light) object.light=*light;
        if(motion) object.motion=*motion;
        if(body) object.rigid_body=*body;
        if(velocity) object.velocity=*velocity;
        // A controller's capsule and a trigger's volume are read live: changing a size or a mask is
        // a query answer, not a renderer resource, so nothing here reloads.
        if(controller) {
          if(const char *reason=validate_character_controller3d(*controller))
            return invalid(reason,Error3D::InvalidTransform);
          // Nothing to invalidate: the controller's own capsule is measured from its entity's pose when
          // move_and_slide runs, and the collider table holds Collider3D shapes, not this one.
          object.controller=*controller;
        }
        if(trigger) {
          if(const char *reason=validate_trigger_volume3d(*trigger))
            return invalid(reason,Error3D::InvalidTransform);
          if(!same_trigger(*trigger,object.trigger) && object.trigger_slot!=no_trigger) {
            // Resizing, moving, re-masking or disabling a volume can change what it overlaps, so that
            // volume's own baseline is dropped and the next pass reads it again: an entity that was
            // inside a volume which has since moved away gets its Exit instead of staying stuck in the
            // volume, and an entity still inside a volume that was only re-aimed gets a fresh Enter.
            // Only this volume's row is cleared, so a mask edit on one door does not re-report the
            // overlaps every other door was already reporting.
            const auto start=state.trigger_contacts.begin()+long(object.trigger_slot*state.contact_words);
            std::fill(start,start+long(state.contact_words),0);
          }
          object.trigger=*trigger;
        }
        // A rig is authored numbers the view reads every step, so all of them are live: an aim is a
        // per-frame input, an orbit distance is a zoom, and smoothing is a feel knob. The target is
        // re-resolved on any change, because a game can hand the view to another character - the same
        // liveness rule Portal3D's endpoints follow.
        if(rig_view && object.has_rig_view) {
          if(const char *reason=validate_camerarig3d(*rig_view))
            return invalid(reason,Error3D::InvalidTransform);
          if(!same_entity(rig_view->target,object.rig_view.target)) {
            const auto target=locate(rig_view->target);
            if(rig_view->target&&target==scene_end)
              return invalid("CameraRig3D target needs a live prepared entity with Transform3D",Error3D::InvalidTransform);
            object.rig_target_object=target;
            // A different character means a different place to stand: ease from the new focus rather
            // than swinging the eye across the level from the old one.
            object.rig_seeded=false;
          }
          object.rig_view=*rig_view;
        }
        // Category and mask are copied live: queries read them at once and the physics body takes them
        // with the next step. The reload refusal above already covers the geometry fields same_collider compares.
        if(collider && (collider->category!=object.collider.category||collider->mask!=object.collider.mask)) {
          object.collider.category=collider->category;
          object.collider.mask=collider->mask;
          // A category is what a mask test reads off the measured volume, so a live category edit has
          // to reach the table too. The refresh's pose check will not re-measure a collider that has
          // not moved, so this is written directly rather than by marking the level dirty.
          if(object.collider_slot!=scene_end&&object.collider_slot<state.collider_volumes.size())
            state.collider_volumes[object.collider_slot].category=collider->category;
        }
        // The shared validator below already checks a changed rope, so only the
        // appearance fields that make the renderer calls worth repeating are read here.
        if(rope && changed(*rope,object.rope)) {
          if(rope->visible!=object.rope.visible || rope->cast_shadows!=object.rope.cast_shadows ||
             rope->lighting!=object.rope.lighting || rope->double_sided!=object.rope.double_sided ||
             rope->r!=object.rope.r || rope->g!=object.rope.g || rope->b!=object.rope.b)
            ++object.options_version;
          object.rope=*rope;
        }
        if(zone) object.zone=*zone;
        if(joint) {
          object.joint=*joint;
          const auto a=locate(joint->a),b=locate(joint->b);
          if(joint->enabled && (a==scene_end || b==scene_end))
            return invalid("Joint3D needs live prepared body targets",Error3D::InvalidTransform);
          object.joint_a_document=a==scene_end?scene_end:state.objects[a].document_index;
          object.joint_b_document=b==scene_end?scene_end:state.objects[b].document_index;
        }
        const char *reason=nullptr;
        if(body) reason=validate_rigidbody3d(*body);
        if(!reason && velocity) reason=validate_velocity3d(*velocity);
        if(!reason && motion) reason=validate_motion3d(*motion);
        if(!reason && joint) reason=validate_joint3d(*joint);
        if(!reason && rope) reason=validate_rope3d(*rope);
        if(!reason && zone) reason=validate_buoyancyzone3d(*zone);
        // Zone graphs are edited live in the editor and by doors in a game, so all three
        // components are polled: nothing here reloads, and toggling Portal3D::open must
        // allocate nothing. Membership and portal endpoints are re-resolved on any change,
        // because a door can be re-aimed at a different pair of rooms at runtime.
        if(!reason && visibility_zone) reason=validate_zone3d(*visibility_zone);
        if(!reason && portal) reason=validate_portal3d(*portal);
        if(reason) return invalid(reason,Error3D::InvalidTransform);
        if(visibility_zone && !same_zone3d(*visibility_zone,object.visibility_zone)) {
          object.visibility_zone=*visibility_zone;
          // Resizing a room changes which props it contains, so placement buckets refresh.
          state.zone_buckets_dirty=true;
        }
        // A zone entity can be destroyed without the door that points at it changing, so
        // liveness is re-checked every poll the way Parent3D's is.
        if(portal && (!same_portal(*portal,object.portal) || (portal->zone_a && !world.alive(portal->zone_a)) ||
                      (portal->zone_b && !world.alive(portal->zone_b)))) {
          const auto first=locate(portal->zone_a),second=locate(portal->zone_b);
          if((portal->zone_a && first==scene_end) || (portal->zone_b && second==scene_end))
            return invalid("Portal3D needs live prepared Zone3D targets",Error3D::InvalidTransform);
          // Re-aiming a door changes the graph itself, so the adjacency list is rebuilt on the
          // next frame rather than needing a reload.
          if(object.portal_a_object!=first || object.portal_b_object!=second) state.zone_links_dirty=true;
          object.portal_a_object=first;object.portal_b_object=second;
          object.portal=*portal;
        }
        // A cheaper mesh has to be loaded with the scene, so naming a different one is a
        // reload like MeshRenderer3D::mesh is. The two distances are live: a game can pull
        // its LOD swap points in when a frame goes long, and only the compacted copy of the
        // two authored fields has to move.
        if(lod && (std::strncmp(lod->mesh_1,object.lod.mesh_1,path_field_size) ||
                   std::strncmp(lod->mesh_2,object.lod.mesh_2,path_field_size)))
          return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
        if(lod && (lod->dist_1!=object.lod.dist_1 || lod->dist_2!=object.lod.dist_2)) {
          if(const char *reason=validate_lod3d(*lod)) return invalid(reason,Error3D::InvalidTransform);
          object.lod.dist_1=lod->dist_1;object.lod.dist_2=lod->dist_2;
          for(uint8_t level=0;level<object.lod_count;++level) {
            const float distance=object.lod_field[level]==0?lod->dist_1:lod->dist_2;
            object.lod_dist2[level]=distance*distance;
          }
        }
        // A rig's files are loaded with the scene, so naming different ones is a reload like
        // MeshRenderer3D::mesh is. Everything else about a rig is live, because a character changes
        // animation constantly and the whole point is that doing so costs nothing: its clips were all
        // loaded with the scene, so switching only points the player at another one.
        if(animator && (std::strncmp(animator->skeleton,object.animator.skeleton,path_field_size) ||
                        std::strncmp(animator->animations,object.animator.animations,path_field_size)))
          return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
        if(animator && !same_animator(*animator,object.animator)) {
          if(const char *reason=validate_animator3d(*animator)) return invalid(reason,Error3D::InvalidTransform);
          if(object.rig) if(const char *reason=follow_animator(*object.rig,*animator,&object.animator))
            return invalid(reason,Error3D::InvalidTransform);
          // Flipping enabled off leaves the mesh holding the last pose it was given, which is what a
          // frozen character should look like.
          object.animator=*animator;
        }
        if(membership && (!same_entity(membership->zone,object.membership_entity) ||
                          (membership->zone && !world.alive(membership->zone)))) {
          const auto target=locate(membership->zone);
          if(membership->zone && (target==scene_end || !state.objects[target].has_visibility_zone))
            return invalid("ZoneMember3D needs a live prepared Zone3D target",Error3D::InvalidTransform);
          // A prop pinned to another room moves between draw buckets, which is a re-bucket,
          // not a reload.
          if(object.membership_object!=target) state.zone_buckets_dirty=true;
          object.membership_object=target;object.membership_entity=membership->zone;
          object.membership=*membership;
        }
        if(sprite && changed(*sprite,object.sprite)) {
          if(std::strncmp(sprite->asset,object.sprite.asset,path_field_size))
            return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
          if(const char *sprite_reason=validate_sprite3d(*sprite)) return invalid(sprite_reason,Error3D::InvalidTransform);
          if(std::strncmp(sprite->clip,object.sprite.clip,string_field_size)) {
            if(object.sprite_draw==scene_end || !detail::select_sprite_clip(state.billboards[object.sprite_draw],sprite->clip))
              return invalid("Unknown Sprite3D clip; reload to refresh asset definitions",Error3D::InvalidTexture);
          }
          std::memcpy(&object.sprite,sprite,sizeof(*sprite));
        }
        if(ui && changed(*ui,object.ui)) {
          if(std::strncmp(ui->asset,object.ui.asset,path_field_size))
            return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
          if(const char *ui_reason=validate_ui3d(*ui)) return invalid(ui_reason,Error3D::InvalidTransform);
          std::memcpy(&object.ui,ui,sizeof(*ui));
        }
        // Everything a decal can change at runtime - which game spawned it, whether it has faded
        // out, how far off the wall it sits - is live: the image is chosen at prepare, and the rest
        // is a Billboard3DValue the renderer takes per frame.
        if(decal && changed(*decal,object.decal)) {
          if(std::strncmp(decal->texture,object.decal.texture,path_field_size))
            return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
          if(const char *reason=validate_decal3d(*decal)) return invalid(reason,Error3D::InvalidRenderOptions);
          std::memcpy(&object.decal,decal,sizeof(*decal));
        }
        if(emitter && changed(*emitter,object.emitter)) {
          if(std::strncmp(emitter->clip,object.emitter.clip,path_field_size))
            return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
          if(const auto *reason=validate_audio_emitter3d(*emitter)) return invalid(reason,Error3D::InvalidRenderOptions);
          std::memcpy(&object.emitter,emitter,sizeof(*emitter));
        }
        if(audio_zone && changed(*audio_zone,object.audio_zone)) {
          if(const auto *reason=validate_audio_zone3d(*audio_zone)) return invalid(reason,Error3D::InvalidRenderOptions);
          object.audio_zone=*audio_zone;
        }
        if(post_fx) {
          if(!object.has_camera && parent && parent->parent)
            return invalid("PostFx3D needs a camera or a root entity",Error3D::InvalidTransform);
          if(changed(*post_fx,object.post_fx)) {
            if(const auto *reason=validate_post_fx3d(*post_fx)) return invalid(reason,Error3D::InvalidRenderOptions);
            object.post_fx=*post_fx;
          }
        }
        if(uv_scroll && changed(*uv_scroll,object.uv_scroll)) {
          if(const auto *reason=validate_uvscroll3d(*uv_scroll)) return invalid(reason,Error3D::InvalidRenderOptions);
          object.uv_scroll=*uv_scroll;
        }
        if(motion && motion->enabled && collider && (!body || body->mode!=PhysicsMode3D::Kinematic))
          return invalid("Motion3D collider motion requires a kinematic RigidBody3D",Error3D::InvalidTransform);
        // These copies were kept because every field agrees. Take the padding and the bytes after a
        // terminator too, or the quick check above would never see this object as unchanged.
        const auto take_bytes=[](void *cached,const void *live,size_t size) { std::memcpy(cached,live,size); };
        if(parent) take_bytes(&object.parent_entity,parent,sizeof(*parent));
        if(visibility_zone) take_bytes(&object.visibility_zone,visibility_zone,sizeof(*visibility_zone));
        if(portal) take_bytes(&object.portal,portal,sizeof(*portal));
        if(membership) take_bytes(&object.membership,membership,sizeof(*membership));
        if(animator) take_bytes(&object.animator,animator,sizeof(*animator));
        poll.settled=true;
      }
      // ParticleEmitter3D is polled from its own short list, so objects without one cost nothing here.
      if(!state.particles.empty()) {
        const auto *effects=world.component_pool<ParticleEmitter3D>();
        for(auto &emitter:state.particles.emitters) {
          const auto &object=state.objects[emitter.object];
          if(!object.alive) continue;
          const auto *live=effects?effects->get(object.entity):nullptr;
          if(!live) return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
          if(!changed(*live,emitter.value)) continue;
          if(const char *reason=validate_particle_emitter3d(*live)) return invalid(reason,Error3D::InvalidTransform);
          changed_emitters=true;
        }
      }
      // So is Vfx3D.
      if(!state.effects.empty()) {
        const auto *effects=world.component_pool<Vfx3D>();
        for(auto &source:state.effects.sources) {
          const auto &object=state.objects[source.object];
          if(!object.alive) continue;
          const auto *live=effects?effects->get(object.entity):nullptr;
          if(!live) return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
          if(!changed(*live,source.value)) continue;
          if(const char *reason=validate_vfx3d(*live)) return invalid(reason,Error3D::InvalidTransform);
          if(live->copies!=source.value.copies || std::strncmp(live->asset,source.value.asset,path_field_size))
            return invalid("Vfx3D asset and copies are prepared when the scene loads; reload to change them");
          changed_effects=true;
        }
      }
      // Ragdoll3D is polled from its own short list, so objects without one cost nothing here.
      if(!state.limp_controls.empty()) {
        const auto *ragdolls=world.component_pool<Ragdoll3D>();
        for(auto &control:state.limp_controls) {
          const auto &object=state.objects[control.object];
          if(!object.alive) continue;
          const auto *live=ragdolls?ragdolls->get(object.entity):nullptr;
          if(!live) return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
          if(!changed(*live,control.value)) continue;
          if(const char *reason=validate_ragdoll3d(*live)) return invalid(reason,Error3D::InvalidTransform);
          control.value=*live;control.failed=false;
        }
      }
      const bool surroundings_known=state.surroundings.each([&](auto &parts,auto validate) {
        using Component=std::decay_t<decltype(parts.front().value)>;
        if(same_structure && parts.empty()) return true;
        const auto *pool=world.component_pool<Component>();
        size_t found=0;
        for(auto &part:parts) {
          const auto &object=state.objects[part.object];
          if(!object.alive) continue;
          const auto *live=pool?pool->get(object.entity):nullptr;
          if(!live) return invalid("3D structure/collider geometry/asset path changed; reload or restore to refresh prepared resources");
          ++found;
          if(!changed(*live,part.value)) continue;
          if(const char *reason=validate(*live)) return invalid(reason,Error3D::InvalidRenderOptions);
          if constexpr(std::is_same_v<Component,Sky3D>)
            if((*live->picture && !state.sky_image(live->picture,GpuTexture::SkyUse::Picture)) ||
               (*live->cloud_picture && !state.sky_image(live->cloud_picture,GpuTexture::SkyUse::Clouds)))
              return invalid("Sky3D picture is not loaded; name it in the scene or call Scene3D::preload_sky_picture or preload_cloud_picture first",Error3D::InvalidTexture);
          part.value=*live;
        }
        // One more in the pool was added since the load.
        return same_structure || !pool || pool->size()==found ||
          invalid("New 3D entity needs explicit reload/restore to prepare its resources");
      });
      if(!surroundings_known) return false;
      if(!same_structure) {
        PreparedEntityCheck membership{state.entities};
        world.each<Transform3D>(membership);
        world.each<MeshRenderer3D>(membership);
        world.each<Camera3D>(membership);
        world.each<Light3D>(membership);
        world.each<Collider3D>(membership);
        world.each<CharacterController3D>(membership);
        world.each<TriggerVolume3D>(membership);
        world.each<CameraRig3D>(membership);
        world.each<Joint3D>(membership);
        world.each<Rope3D>(membership);
        world.each<BuoyancyZone3D>(membership);
        world.each<Sprite3D>(membership);
        world.each<Ui3D>(membership);
        world.each<Decal3D>(membership);
        world.each<UvScroll3D>(membership);
        world.each<PostFx3D>(membership);
        world.each<AudioEmitter3D>(membership);
        world.each<AudioZone3D>(membership);
        world.each<Zone3D>(membership);
        world.each<Portal3D>(membership);
        world.each<ZoneMember3D>(membership);
        world.each<Animator3D>(membership);
        // Every prepared Ragdoll3D was found above, so one more in the pool was added since the load.
        const auto *ragdolls=world.component_pool<Ragdoll3D>();
        size_t prepared_ragdolls=0;
        for(const auto &control:state.limp_controls) if(state.objects[control.object].alive) ++prepared_ragdolls;
        if(ragdolls && ragdolls->size()!=prepared_ragdolls) membership.unknown=true;
        const auto *effects=world.component_pool<ParticleEmitter3D>();
        size_t prepared_effects=0;
        for(const auto &emitter:state.particles.emitters) if(state.objects[emitter.object].alive) ++prepared_effects;
        if(effects && effects->size()!=prepared_effects) membership.unknown=true;
        const auto *files=world.component_pool<Vfx3D>();
        size_t prepared_files=0;
        for(const auto &source:state.effects.sources) if(state.objects[source.object].alive) ++prepared_files;
        if(files && files->size()!=prepared_files) membership.unknown=true;
        if(membership.unknown)
          return invalid("New 3D entity needs explicit reload/restore to prepare its resources");
        gather_polled(state,world);
        state.structure_version=world.structure_version();
      }
      if(!hierarchy_values(state)) return invalid("Parent3D hierarchy has a cycle, dead parent or unrepresentable transform",Error3D::InvalidTransform);
      // After the poses, because an effect that is switched on starts where its entity is now.
      if(changed_emitters) {
        const auto *effects=world.component_pool<ParticleEmitter3D>();
        for(auto &emitter:state.particles.emitters) {
          const auto &object=state.objects[emitter.object];
          const auto *live=object.alive?effects->get(object.entity):nullptr;
          if(live && changed(*live,emitter.value)) state.particles.change(emitter,*live,object.world);
        }
      }
      if(changed_effects) {
        const auto *effects=world.component_pool<Vfx3D>();
        for(auto &source:state.effects.sources) {
          const auto &object=state.objects[source.object];
          const auto *live=object.alive?effects->get(object.entity):nullptr;
          if(live && changed(*live,source.value)) state.effects.change(source,*live,object.world);
        }
      }
      return true;
    }
    // Starts a play of the effect on `entity`; play(state, source) returns its id.
    template<class Play> EffectPlay3D play_effect(Entity entity, Play &&play) noexcept {
      auto *state=active.get();
      Error3D ignored;
      if(!state || !entity || state->effects.empty() || !runtime_values(*state,ignored)) return {};
      for(auto &source:state->effects.sources) {
        const auto &object=state->objects[source.object];
        if(object.alive && same_entity(object.entity,entity)) return {play(*state,source)};
      }
      return {};
    }
    static void step_particles(Prepared3D &state, uint32_t ms) noexcept {
      const auto pose_of=[&state](uint32_t index) { return live_pose(state,index); };
      state.particles.step(ms,pose_of);
      state.effects.step(ms,pose_of);
    }
    static const Affine3D *live_pose(const Prepared3D &state, uint32_t index) noexcept {
      return state.objects[index].alive?&state.objects[index].world:nullptr;
    }
    static const Affine3D *drawn_pose(const Prepared3D &state, uint32_t index) noexcept {
      return state.objects[index].alive?&state.objects[index].render_world:nullptr;
    }
    // A room that is not drawn hides the effects that are in it now. `held` ones stay at `pose`.
    static bool effect_shown(const Prepared3D &state, uint32_t index, const Affine3D &pose, bool held) noexcept {
      const auto &object=state.objects[index];
      if(!held && !object.alive) return false;
      if(!state.zone_count) return true;
      const auto slot=!held && object.membership_object!=scene_end?state.objects[object.membership_object].zone_slot:placement_zone(pose,state);
      return slot==no_zone || (state.visible_zones&(1ull<<slot))!=0;
    }
    // Everything effects draw in one frame; solid(piece, pose, held) gets the pieces that are ordinary meshes.
    template<class Solid>
    static void collect_effects(const Prepared3D &state, ParticleFrame3D &output, Vec3D eye, Solid &&solid) {
      output.clear_particles();
      const auto carried=[&state](uint32_t index) { return state.objects[index].carried; };
      if(!state.particles.empty()) state.particles.collect(output.particles,[&state](uint32_t index) {
        return effect_shown(state,index,state.objects[index].render_world,false);
      },carried);
      if(state.effects.empty()) return;
      // A packet grows to this once; then it has the room.
      const auto &room=state.effects.room();
      output.particles.reserve(state.particles.capacity()+room.particles);
      output.particle_images.reserve(room.images);
      output.particle_meshes.reserve(room.meshes);
      state.effects.collect({output.particles,output.particle_images,output.particle_meshes,eye},
        [&state](uint32_t index) { return drawn_pose(state,index); },
        [&state](uint32_t index,const Affine3D &pose,bool held) { return effect_shown(state,index,pose,held); },carried,solid);
    }
    // Solid effect pieces take their colour here, when the scene loads and after a tint changed. The caller
    // holds the session mutex.
    static bool paint_effects(Prepared3D &state, Error3D &error) noexcept {
      for(const auto &piece:state.effects.pieces)
        if(!state.renderer->set_material(piece.instance,piece.texture,state.effects.piece_color(piece),error)) return false;
      state.effects.repaint=false;
      return true;
    }
    // Every query entry point asks the same question first: are the colliders placed where the
    // level now is? One refresh covers every ray in the frame, and the flag is only set by a pose
    // or collider edit, so a frame that changed nothing measures nothing.
    bool query_ready(Prepared3D &state,Error3D &error) noexcept {
      if(!runtime_values(state,error)) return false;
      if(state.collider_bounds_dirty) refresh_collider_bounds(state);
      return true;
    }
    // The scene's one active camera, in the pairing a screen-space marker needs: the camera as the
    // screen sees it, with the screen's own size. A guard-band build renders 352x264 through
    // guard_band_camera3d and crops the centre, so a marker pinned to the wider camera would land
    // off the character it labels; these are deliberately the screen's numbers, which is what
    // Scene3D::pointer() pairs with too.
    bool screen_camera(Prepared3D &state,Camera3DValue &camera) noexcept {
      bool found=false;
      for(const auto &object:state.objects) {
        if(!object.alive||!object.has_camera||!object.camera.active) continue;
        if(found||!world_camera(object,camera,true)) return false;
        found=true;
      }
      return found;
    }

    // What is below a held object in the hierarchy is held too. Parents come first.
    static void refresh_carried(Prepared3D &state) noexcept {
      for(size_t at=0;at<state.hierarchy.size();++at) {
        auto &object=state.objects[state.hierarchy[at]];
        const auto parent=state.hierarchy_parents[at];
        const bool carried=state.shows_held && ((object.has_mesh && object.mesh.held_in_front) || (parent!=scene_end && state.objects[parent].carried));
        if(carried==object.carried) continue;
        object.carried=carried;
        ++object.options_version;
      }
      state.carried_dirty=false;
    }
    static void show_held(Prepared3D &state, bool shown) noexcept {
      if(state.shows_held==shown) return;
      state.shows_held=shown;
      state.carried_dirty=true;
    }

    bool render_values(Prepared3D &state,Error3D &render_error) {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
      profile_detail::Scope values_profile(cpu_profile.render_values);
#endif
      {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope sync_profile(cpu_profile.render_sync);
#endif
      if(!runtime_values(state,render_error)) return false;
      }
      if(state.carried_dirty) refresh_carried(state);
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
      profile_detail::Scope hierarchy_profile(cpu_profile.render_hierarchy);
#endif
      const bool sampled=state.runtime && render_sampler.sample && (!render_sampler.enabled || render_sampler.enabled(render_sampler.context));
      const uint32_t time=sampled && render_sampler.time?render_sampler.time(render_sampler.context):0;
      uint32_t snapped=scene_end;
      for(const auto index:state.hierarchy) {
        auto &object=state.objects[index];
        if(!object.alive) continue;
        if(object.has_camera && object.camera.active && object.camera.pixel_snap && object.camera.projection==Projection3D::Flat) snapped=index;
        object.render_transform=object.transform;
        if(sampled && object.has_transform && !render_sampler.sample(render_sampler.context,object.entity,time,object.render_transform)) {
          render_error=Error3D::InvalidTransform;return false;
        }
        const auto parent=object.parent_object;
        object.render_sampled=sampled && (!same_transform(object.render_transform,object.transform) ||
          (parent!=scene_end && state.objects[parent].render_sampled));
        // The authoritative world pose has already passed hierarchy validation.
        // Rebuild only sampled poses and descendants of sampled ancestors.
        if(!object.render_sampled) {object.render_world=object.world;continue;}
        Transform3DValue local;
        if(object.has_transform && to_transform3d_value(object.render_transform,local)) {render_error=Error3D::InvalidTransform;return false;}
        object.render_world=parent==scene_end?affine3d(local):affine3d_multiply(state.objects[parent].render_world,affine3d(local));
        Affine3D inverse;
        if(!affine3d_inverse(object.render_world,inverse)) {render_error=Error3D::InvalidTransform;return false;}
      }
      if(snapped!=scene_end) snap_to_pixels(state,snapped);
      return true;
    }
    // What a camera keeps in place on the screen: the target of its rig, or the nearest thing it is carried by.
    // An empty object above it may hold the whole level.
    static uint32_t followed(const Prepared3D &state,const Object3D &camera) noexcept {
      if(camera.has_rig_view && camera.rig_view.enabled && camera.rig_view.target) return camera.rig_target_object;
      auto index=camera.parent_object;
      while(index!=scene_end) {
        const auto &object=state.objects[index];
        if(object.has_mesh || object.has_sprite || object.has_controller || object.has_rigid_body || object.has_collider) break;
        index=object.parent_object;
      }
      return index;
    }
    // Draws a flat camera's view from a whole pixel. What it follows moves along, or it would shake against the
    // screen by the part of a pixel the camera lost.
    void snap_to_pixels(Prepared3D &state,uint32_t index) noexcept {
      Camera3DValue view;
      Vec3D forward,right,up;
      if(!world_camera(state.objects[index],view,true) || !camera_basis3d(view,forward,right,up)) return;
      const double pixel=double(view.view_height)*double(Renderer3D::output_scale())/double(Renderer3D::screen_height());
      // Places in a level are often exactly half a pixel apart from a whole one. They must not change sides with
      // every rounding error.
      constexpr double nearest=0.515625;
      const auto missing=[&](Vec3D axis) {
        const double at=vec3d_dot(view.position,axis)/pixel;
        return float((std::floor(at+nearest)-at)*pixel);
      };
      const float across=missing(right),above=missing(up);
      const Vec3D shift{right.x*across+up.x*above,right.y*across+up.y*above,right.z*across+up.z*above};
      const auto target=state.runtime?followed(state,state.objects[index]):scene_end;
      for(const auto slot:state.hierarchy) {
        auto &object=state.objects[slot];
        const auto parent=object.parent_object;
        object.render_shifted=slot==index || slot==target || (parent!=scene_end && state.objects[parent].render_shifted);
        if(!object.render_shifted || !object.alive) continue;
        object.render_world.m[3]+=shift.x;object.render_world.m[7]+=shift.y;object.render_world.m[11]+=shift.z;
        if(parent!=scene_end) continue;
        object.render_transform.x+=shift.x;object.render_transform.y+=shift.y;object.render_transform.z+=shift.z;
      }
    }
    static PostFx3D screen_effects(const Prepared3D &state) noexcept {
      for(const auto index:state.post_fx_objects) {
        const auto &object=state.objects[index];
        if(object.alive && object.has_camera && object.camera.active) return object.post_fx;
      }
      if(state.root_post_fx!=scene_end) {
        const auto &root=state.objects[state.root_post_fx];
        if(root.alive) return root.post_fx;
      }
      return {};
    }
    static bool draws_anything(const Prepared3D &state) noexcept {
      return !state.draws.empty() || !state.rope_draws.empty() || !state.billboards.empty() ||
             state.any_effects() || state.surroundings.drawn();
    }
    // `lanes` lends the effects the renderer's second core; only for a caller that owns an idle renderer.
    static bool draw_layers(Prepared3D *state, blit::Surface &surface, const detail::ScreenLayers3D &layers, Error3D &error,
                            Renderer3D *lanes) noexcept {
      if(!state) return true;
      if(!state->post_fx_objects.empty() && layers.fx.enabled) {
        thread_detail::Lock lock(state->post_fx_mutex);
        if(!state->post_fx.apply(surface,layers.fx,lanes)) { error=Error3D::InvalidSurface;return false; }
      }
      detail::draw_lens_flare3d(surface,layers,lanes);
      return true;
    }
    // What belongs to the frame `renderer` has just drawn.
    static detail::ScreenLayers3D screen_layers(const Renderer3D &renderer, const SceneView3D &view, const PostFx3D &fx) noexcept {
      detail::ScreenLayers3D layers{fx, view.camera, view.environment.sky, renderer.sun_visibility(), {}, view.environment.fog};
      renderer.held_rows(layers.held_first, layers.held_end);
      return layers;
    }

    // The camera and lights of one frame, shared by render() and record().
    struct FrameValues {
      Camera3DValue camera;
      // See lod_level_for().
      float shown = 1;
      Light3DValue directional;
      Light3DValue points[4];
      size_t point_count = 0;
      // Unused slots have an intensity of 0.
      SpotLight3DValue spots[max_spot_lights3d];
    };
    static bool set_spot_lights(Renderer3D &renderer, const SpotLight3DValue *spots, Error3D &error) noexcept {
      for(uint8_t slot = 0; slot < max_spot_lights3d; ++slot)
        if(!renderer.set_spot_light(slot, spots[slot], error)) return false;
      return true;
    }
    bool frame_values(Prepared3D &state, const Camera3DValue *navigation_camera, FrameValues &frame, Error3D &frame_error) {
      if(!render_values(state, frame_error)) return false;

      state.lamps.clear();
      bool have_camera = false, have_directional = false;
      frame.directional.direction = {0, -1, 0};
      frame.directional.intensity = 0;
      // Camera and light values are validated as they are converted; cached transforms were validated
      // when stored (scene read, runtime poll, physics or preview).
      for(const auto &object : state.objects) {
        if(!object.alive) continue;
        if(object.has_camera) {
          Camera3DValue value;
          if(!world_camera(object,value,true)) { frame_error = Error3D::InvalidCamera; return false; }
          if(object.camera.active) {
            if(have_camera) { frame_error = Error3D::InvalidCamera; return false; }
            frame.camera = value; have_camera = true;
          }
        }
        if(object.has_light) {
          Light3DValue value;
          if(!world_light(object,value,true)) { frame_error = Error3D::InvalidLight; return false; }
          if(!value.enabled) continue;
          if(value.kind == LightKind3D::Directional) {
            if(have_directional) { frame_error = Error3D::InvalidLight; return false; }
            frame.directional = value; have_directional = true;
          } else {
            // Point and spot lights are converted and validated here, exactly as before, but
            // only collected: the renderer has four slots for each kind, so which of them reach
            // it is decided once the camera and the zone pass are known (select_frame_lights()).
            // A level may therefore author more than four.
            state.lamps.push_back({value, static_cast<uint16_t>(&object - state.objects.data())});
          }
        }
      }
      if(navigation_camera) frame.camera = *navigation_camera;
      else if(!have_camera) { frame_error = Error3D::InvalidCamera; return false; }
      // The slots are filled after the camera is known, because a lamp behind a wall the
      // pass declined must not spend a slot on geometry nobody can see.
      // Each entity draws the level its distance from this frame's camera selects, decided
      // once here so the submission loop only compares a bit.
      for(auto &object:state.objects) object.lod_level = lod_level_for(object, frame.camera, frame.shown);
      if(state.zone_count) apply_zone_pass(state, frame.camera);
      state.effect_lamps.clear();
      state.effects.lights([&state](uint32_t index) { return drawn_pose(state, index); },
        [&state](uint32_t index, const Affine3D &pose, bool held, const Light3DValue &light) {
          if(effect_shown(state, index, pose, held)) state.effect_lamps.push_back({light, no_object});
        });
      select_frame_lights(state, frame);
      return true;
    }
    // Weather stops in a room, which is a Zone3D that is not always drawn.
    static bool indoors(const Prepared3D &state, Vec3D eye) noexcept {
      for(uint16_t slot = 0; slot < state.zone_count; ++slot) {
        const auto &object = state.objects[state.zone_object[slot]];
        if(!object.alive || object.visibility_zone.always_visible) continue;
        const float *low = object.zone_low, *high = object.zone_high;
        if(eye.x >= low[0] && eye.x <= high[0] && eye.y >= low[1] && eye.y <= high[1] && eye.z >= low[2] && eye.z <= high[2]) return true;
      }
      return false;
    }
    // One fixed step of every clock in the surroundings.
    static void advance_surroundings(Prepared3D &state, World &world) noexcept {
      auto &parts = state.surroundings;
      constexpr double seconds = double(step_ms) / 1000.0;
      const auto turn = [](double &clock, double turns) { clock += turns; clock -= std::floor(clock); };
      for(auto &part : parts.skies) {
        turn(part.clock, seconds * double(part.value.cloud_speed) * double(effects::cloud_turns_per_second) / double(part.value.cloud_size));
        turn(part.turned, seconds * double(part.value.picture_speed) / 360.0);
        if(!(part.value.day_seconds > 0) || !part.value.enabled) continue;
        auto *live = world.get<Sky3D>(state.objects[part.object].entity);
        if(!live) continue;
        // Anything else is a time the game or author has set.
        if(float(part.hours) != live->time) part.hours = double(live->time);
        constexpr double day = 24;
        part.hours += seconds * day / double(part.value.day_seconds);
        part.hours -= day * std::floor(part.hours / day);
        live->time = part.value.time = float(part.hours);
      }
      for(auto &part : parts.weathers) part.clock += seconds;
      for(auto &part : parts.waters) turn(part.clock, seconds * double(part.value.speed) * double(effects::water_turns_per_second));
    }
    // Where a Water3D lies and how large it is; the turn about y is all that is left of a tilt.
    static Water3DValue water_sheet(const Water3D &water, const Affine3D &world) noexcept {
      const auto &m = world.m;
      Water3DValue value;
      value.position = {m[3], m[7], m[11]};
      value.yaw = std::atan2(-m[8], m[0]);
      value.size_x = water.size_x * std::hypot(m[0], m[4], m[8]);
      value.size_z = water.size_z * std::hypot(m[2], m[6], m[10]);
      value.round = water.round;
      return value;
    }
    struct PlacedBillboard {
      Affine3D pose;
      Billboard3DValue value;
      bool shown() const noexcept { return value.visible && value.opacity; }
    };
    // What one billboard draws for an eye; `world` is its object's pose.
    static PlacedBillboard place_billboard(const Prepared3D &state, const detail::SceneBillboard3D &draw, const Affine3D &world,
                                           Vec3D eye) noexcept {
      if(draw.beam != draw.no_beam) {
        const auto &beam = state.surroundings.beams[draw.beam].value;
        Affine3D aimed = world;
        if(beam.forward) for(int row = 0; row < 12; row += 4) std::swap(aimed.m[row + 1], aimed.m[row + 2]);
        const auto placed = effects::beam_pose(aimed, eye, beam.length, std::max(beam.start_width, beam.end_width));
        return {placed.pose, detail::beam_billboard(beam, placed.opacity)};
      }
      const auto &object = state.objects[draw.object];
      // A decal's quad sits in front of the surface it was stuck to, so its pose carries the
      // depth_bias; placed and camera-facing billboards use the entity's pose unchanged.
      PlacedBillboard placed{draw.decal ? detail::decal_pose(world, object.decal.depth_bias) : world, detail::billboard_value(object, draw)};
      placed.value.held_in_front = object.carried;
      return placed;
    }
    static bool texture_outdated(const Prepared3D &state, const detail::SceneBillboard3D &draw) noexcept {
      if(draw.beam == draw.no_beam) return draw.texture_dirty;
      const auto &beam = state.surroundings.beams[draw.beam].value;
      return draw.beam_taper != effects::beam_taper(beam.start_width, beam.end_width);
    }
    static void build_beam(Prepared3D &state, detail::SceneBillboard3D &draw) noexcept {
      const auto &beam = state.surroundings.beams[draw.beam].value;
      effects::build_beam_image(beam.start_width, beam.end_width, state.beam_image.alpha.data());
      draw.beam_taper = effects::beam_taper(beam.start_width, beam.end_width);
    }
    // The caller holds the session mutex.
    static bool upload_billboard(Prepared3D &state, detail::SceneBillboard3D &draw, Error3D &error) noexcept {
      const bool beam = draw.beam != draw.no_beam;
      if(beam) build_beam(state, draw);
      const auto &pixels = beam ? state.beam_image : draw.panel->texture();
      if(!state.renderer->update_texture(draw.texture, {pixels.pixels.data(), pixels.width, pixels.height, pixels.alpha.data()}, error)) return false;
      draw.texture_dirty = false;
      return true;
    }
    // Turns the surroundings into what one frame draws, and lets the time of day set the light.
    void surround(const Prepared3D &state, SceneView3D &view) const noexcept {
      const auto &parts = state.surroundings;
      const auto color = [](uint32_t r, uint32_t g, uint32_t b) { return Color3D{uint8_t(r), uint8_t(g), uint8_t(b)}; };
      const auto alive = [&](const auto &list) { return !list.empty() && state.objects[list.front().object].alive; };
      auto &around = view.environment;
      // Without a sky everything looks as in full daylight.
      DayState3D day;
      const bool sky = alive(parts.skies) && parts.skies.front().value.enabled;
      if(sky) {
        const auto &part = parts.skies.front();
        day = day_state3d(part.value.time, part.value.sunset_yaw);
        const auto &value = part.value;
        const auto *painted = *value.picture ? state.sky_image(value.picture, GpuTexture::SkyUse::Picture) : nullptr;
        const float clouds = painted && !value.picture_clouds ? 0 : value.clouds;
        tint_sky3d(day, {color(value.sky_r, value.sky_g, value.sky_b), color(value.horizon_r, value.horizon_g, value.horizon_b),
                         color(value.cloud_r, value.cloud_g, value.cloud_b), color(value.cloud_shade_r, value.cloud_shade_g, value.cloud_shade_b),
                         color(value.ground_r, value.ground_g, value.ground_b)});
        set_clouds3d(day, clouds);
        // A painted sky brings its own colours and stars; the sun and moon stay for the light.
        if(painted) {
          auto &sky_value = day.sky;
          sky_value.top = painted->sky.top;
          sky_value.middle = painted->sky.middle;
          sky_value.horizon = day.fog = painted->sky.horizon;
          sky_value.ground = painted->sky.ground;
          sky_value.stars = 0;
          sky_value.picture = painted->handle;
          const double turned = double(value.picture_yaw) / 360.0 + part.turned;
          sky_value.picture_turn = float(turned - std::floor(turned));
          sky_value.picture_smooth = value.picture_smooth;
        }
        around.sky = day.sky;
        // Clouds that are not drawn must not make the picture look changed.
        if(clouds > 0) {
          around.sky.cloud_softness = value.cloud_softness;
          around.sky.cloud_detail = value.cloud_detail;
          around.sky.cloud_size = value.cloud_size;
          const auto *shape = *value.cloud_picture ? state.sky_image(value.cloud_picture, GpuTexture::SkyUse::Clouds) : nullptr;
          if(shape) around.sky.cloud_shape = shape->handle;
        }
        around.sky.cloud_phase = clouds > 0 || !painted ? float(part.clock) : 0;
        around.sky.lens_flare = part.value.lens_flare;
        if(part.value.drive_light) {
          view.light_direction = day.light_direction;
          view.light_color = day.light_color;
          view.light_intensity *= day.light_strength;
          view.ambient *= day.ambient;
          view.shadows.opacity *= day.shadow_strength;
        }
      }
      if(alive(parts.fogs)) {
        const auto &fog = parts.fogs.front().value;
        around.fog = {fog.enabled, fog.start, fog.end, sky && fog.use_sky_color ? day.fog : color(fog.r, fog.g, fog.b), fog.skip_hidden};
      }
      // Water without a sky mirrors what is drawn behind it instead.
      if(!sky) around.sky.top = around.sky.middle = around.sky.horizon = around.sky.ground =
        around.fog.enabled ? around.fog.color : session->config.renderer.clear_color;
      if(alive(parts.weathers)) {
        const auto &part = parts.weathers.front();
        const auto &weather = part.value;
        constexpr Color3D rain{206, 220, 236}, snow{244, 248, 255};
        around.weather = {weather.enabled && !indoors(state, view.camera.position), weather.kind, weather.amount, weather.wind_x, weather.wind_z,
                          part.clock, tinted3d(weather.kind == WeatherKind3D::Snow ? snow : rain, day.tint)};
      }
      for(const auto &part : parts.waters) {
        const auto &object = state.objects[part.object];
        const auto &water = part.value;
        if(!object.alive || !water.visible || !submitted(state, part.object)) continue;
        auto &value = around.water[around.water_count++];
        value = water_sheet(water, object.render_world);
        value.color = tinted3d(color(water.r, water.g, water.b), day.tint);
        value.clarity = water.clarity;
        value.reflection = water.reflection;
        value.ripples = water.ripples;
        value.phase = float(part.clock);
      }
    }
    // The picture a live MeshRenderer3D asks for, or null when it needs none or was never loaded.
    static const GpuTexture *loaded_reflection(const Prepared3D &state, const MeshRenderer3D &mesh) noexcept {
      if(mesh.reflection <= ReflectionLook3D::None) return nullptr;
      if(mesh.reflection != ReflectionLook3D::Picture) return state.reflection(mesh.reflection);
      const auto image = state.cpu->texture_names.find(path_text(mesh.reflection_picture));
      return image == state.cpu->texture_names.end() ? nullptr : state.reflection(mesh.reflection, image->second.get());
    }
    // The one place where a frame's values become a SceneView3D, and the one where a SceneView3D reaches
    // the renderer, so direct and recorded frames cannot differ. Call it once the camera and zones are final.
    SceneView3D scene_view(const Prepared3D &state, const FrameValues &frame) const noexcept {
      SceneView3D view;
      view.camera = frame.camera;
      view.light_direction = frame.directional.direction;
      view.light_color = frame.directional.color;
      view.light_intensity = frame.directional.intensity;
      view.shadows = frame.directional.shadows;
      view.ambient = frame.directional.ambient;
      for(size_t slot = 0; slot < 4; ++slot) {
        const auto &point = frame.points[slot];
        const bool lit = slot < frame.point_count;
        view.points[slot] = {point.position, point.color, lit ? point.range : 1, lit ? point.intensity : 0};
      }
      std::copy(std::begin(frame.spots), std::end(frame.spots), view.spots);
      if(state.surroundings.drawn()) surround(state, view);
      if(const auto *sky = state.reflection(ReflectionLook3D::Sky)) view.sky_reflection = sky->handle;
      return view;
    }
    static bool apply_view(Renderer3D &renderer, const SceneView3D &view, const std::vector<RoundShadow3DValue> &shadows, Error3D &error) {
      if(!renderer.set_camera(view.camera, error) ||
         !renderer.set_directional_light(view.light_direction, view.light_color, view.light_intensity, error) ||
         !renderer.set_directional_shadows(view.shadows, error) || !renderer.set_ambient(view.ambient, error) ||
         !renderer.set_round_shadows(shadows.data(), shadows.size(), error) || !renderer.set_environment(view.environment, error)) return false;
      // A scene without a sky mirrors a plain bright day.
      if(view.sky_reflection &&
         !renderer.update_reflection(view.sky_reflection, view.environment.sky.enabled ? view.environment.sky : Sky3DValue{}, error)) return false;
      for(uint8_t slot = 0; slot < 4; ++slot) {
        const auto &point = view.points[slot];
        if(!renderer.set_point_light(slot, point.position, point.color, point.range, point.intensity, error)) return false;
      }
      return set_spot_lights(renderer, view.spots, error);
    }
    // A frame with only the background.
    static bool clear_view(Renderer3D &renderer, blit::Surface &surface, Error3D &error) {
      return renderer.set_directional_shadows({}, error) && renderer.set_round_shadows(nullptr, 0, error) &&
             renderer.set_environment({}, error) && renderer.set_particles(nullptr, 0, error) &&
             set_spot_lights(renderer, SceneView3D().spots, error) &&
             renderer.render_instances(surface, nullptr, 0, error);
    }
    // Round shadows of one frame: one ray down per shadow the camera could see. Call it once the camera
    // and zones are final.
    static void find_round_shadows(Prepared3D &state, const Camera3DValue &camera, std::vector<RoundShadow3DValue> &shadows) noexcept {
      shadows.clear();
      if(state.surroundings.round_shadows.empty()) return;
      if(state.collider_bounds_dirty) refresh_collider_bounds(state);
      const Frustum3D view(camera);
      for(const auto &source : state.surroundings.round_shadows) {
        const auto &object = state.objects[source.object];
        const auto &value = source.value;
        if(!object.alive || !value.visible || (object.has_mesh && !object.mesh.visible) || !submitted(state, source.object)) continue;
        const auto &m = object.render_world.m;
        RoundShadowStyle3D style;
        style.radius = value.radius * std::max(std::hypot(m[0], m[4], m[8]), std::hypot(m[2], m[6], m[10]));
        style.opacity = value.opacity;
        style.max_height = value.max_height;
        Vec3D feet{m[3] + m[1] * value.feet_y, m[7] + m[5] * value.feet_y, m[11] + m[9] * value.feet_y};
        if(object.rig && object.rig->ragdoll) {
          // A limp body leaves its entity behind: use the middle of its joints and the lowest of them.
          const auto &body = object.rig->ragdoll->body;
          const unsigned count = body.particle_count();
          feet = {0, INFINITY, 0};
          for(unsigned index = 0; index < count; ++index) {
            const auto joint = body.particle(index);
            feet.x += joint.x / float(count);
            feet.y = std::min(feet.y, joint.y - body.particle_radius(index));
            feet.z += joint.z / float(count);
          }
        }
        const float reach = style.radius;
        if(!view.intersects_box({feet.x - reach, feet.y - style.max_height - reach, feet.z - reach}, {feet.x + reach, feet.y + reach, feet.z + reach})) continue;
        LevelQuery3D query{state, value.collision_mask};
        query.ignore = source.object;
        query.skip_surrounding = true;
        const auto below = [&query](Vec3D origin, float distance, RoundShadowGround3D &ground) {
          ShapeContact3D contact;
          if(!query(origin, {0, -1, 0}, distance, 0, contact)) return false;
          ground = {contact.point, contact.normal};
          return true;
        };
        RoundShadow3DValue shadow;
        if(find_round_shadow3d(feet, style, below, shadow)) shadows.push_back(shadow);
      }
    }
    // The world box of a Zone3D: authored half-extents taken through the entity's world pose.
    // An unrotated pose gives exactly to_zone3d_bounds(); a rotated or parented pose gives the
    // axis-aligned box around the rotated extents, which is still conservative because the
    // frustum test only ever declines a box wholly outside the view volume. validate_zone3d
    // ran on prepare and the poll re-runs it on every live edit, so the extents are finite
    // and positive here. Called when the pose or the component changes, never per frame.
    static void zone_bounds(const Object3D &object, const Affine3D &pose, float *low, float *high) noexcept {
      const Vec3D extent{object.visibility_zone.half_x, object.visibility_zone.half_y, object.visibility_zone.half_z};
      const float ex = std::fabs(affine3d_vector(pose, {extent.x, 0, 0}).x) +
                       std::fabs(affine3d_vector(pose, {0, extent.y, 0}).x) +
                       std::fabs(affine3d_vector(pose, {0, 0, extent.z}).x);
      const float ey = std::fabs(affine3d_vector(pose, {extent.x, 0, 0}).y) +
                       std::fabs(affine3d_vector(pose, {0, extent.y, 0}).y) +
                       std::fabs(affine3d_vector(pose, {0, 0, extent.z}).y);
      const float ez = std::fabs(affine3d_vector(pose, {extent.x, 0, 0}).z) +
                       std::fabs(affine3d_vector(pose, {0, extent.y, 0}).z) +
                       std::fabs(affine3d_vector(pose, {0, 0, extent.z}).z);
      const Vec3D centre{pose.m[3], pose.m[7], pose.m[11]};
      low[0] = centre.x - ex; high[0] = centre.x + ex;
      low[1] = centre.y - ey; high[1] = centre.y + ey;
      low[2] = centre.z - ez; high[2] = centre.z + ez;
    }
    // Assign a dense slot to every prepared Zone3D and rebuild the portal adjacency the BFS
    // walks: two entries per Portal3D, in storage reserved when the scene was prepared, so
    // rebuilding allocates nothing. Called by prepare once the objects, the hierarchy and the
    // authored links are all known, and by the pass when a live edit re-aimed a door.
    bool prepare_zones(Prepared3D &state) noexcept {
      build_zone_graph(state);
      state.zone_links_dirty = false;
      bucket_zones(state);
      state.visible_zones = ~0ull;
      return true;
    }
    // The per-frame decision: which zones to submit, cached for zone_visible() and for the
    // point-light selection. The pass is O(zones + reached portals), allocates nothing, and
    // costs about 0.25 us per zone on a 1 GHz Miyoo Mini Plus (docs/3DPerformance.md,
    // miyoo-portals.json) - the ladder that justified writing it.
    void apply_zone_pass(Prepared3D &state, const Camera3DValue &camera) noexcept {
      if(state.zone_count == 0) { state.visible_zones = ~0ull; return; }
      state.visible_zones = visible_zone_mask(state, camera);
    }
    bool build_zone_graph(Prepared3D &state) noexcept {
      state.zone_count = 0;
      std::fill(state.zone_object, state.zone_object + max_visibility_zones, uint16_t(0));
      std::fill(state.link_head, state.link_head + max_visibility_zones, uint16_t(no_link));
      for(auto &object:state.objects) object.zone_slot = no_zone;
      // stage_object refuses a scene with more than max_visibility_zones Zone3D components, so
      // this loop cannot pass the end of the table; the bound is written anyway because the
      // arrays it fills are fixed size.
      for(size_t index = 0; index < state.objects.size() && state.zone_count < max_visibility_zones; ++index) {
        auto &object = state.objects[index];
        if(!object.has_visibility_zone) continue;
        object.zone_slot = state.zone_count;
        state.zone_object[state.zone_count++] = uint16_t(index);
      }
      state.links.clear();
      if(state.zone_count == 0) { state.zone_buckets_dirty = true; return true; }
      // A door with only one room at its end opens onto unzoned ground: nothing to traverse,
      // and unzoned ground is always submitted, so such a door needs no link at all.
      for(size_t index = 0; index < state.objects.size(); ++index) {
        const auto &object = state.objects[index];
        if(!object.has_portal) continue;
        if(object.portal_a_object == scene_end || object.portal_b_object == scene_end) continue;
        const auto a = state.objects[object.portal_a_object].zone_slot;
        const auto b = state.objects[object.portal_b_object].zone_slot;
        if(a == no_zone || b == no_zone) continue;
        state.links.push_back({a, b, uint32_t(index), state.link_head[a]});
        state.link_head[a] = uint16_t(state.links.size() - 1);
        state.links.push_back({b, a, uint32_t(index), state.link_head[b]});
        state.link_head[b] = uint16_t(state.links.size() - 1);
      }
      state.zone_buckets_dirty = true;
      return true;
    }
    // Sort one container into contiguous per-zone runs so submitting a zone is a range, not a
    // search. Only positions in the vector move: no renderer handle is created, destroyed or
    // re-configured, and a scene with no zones has exactly one run covering the container in
    // its original order (stable_sort keeps objects that share a slot in object order, which
    // is how they were staged) - that is why bucketing cannot change an unzoned frame.
    template<class Container>
    static void bucket(Prepared3D &state, Container &items, std::vector<ZoneSlice> &slices) noexcept {
      const auto unzoned = state.zone_count;
      slices.assign(size_t(unzoned) + 1, ZoneSlice{});
      std::stable_sort(items.begin(), items.end(), [&state, unzoned](const auto &a, const auto &b) {
        const auto left = state.objects[a.object].visibility_slot;
        const auto right = state.objects[b.object].visibility_slot;
        // Objects with no zone of their own sort as one run at the end of the range table.
        const auto first = left == no_zone ? unzoned : left;
        const auto second = right == no_zone ? unzoned : right;
        if(first != second) return first < second;
        return a.object < b.object;
      });
      for(size_t run = 0; run < items.size();) {
        const auto raw = state.objects[items[run].object].visibility_slot;
        const auto slot = raw == no_zone ? unzoned : raw;
        size_t end = run;
        while(end < items.size() && state.objects[items[end].object].visibility_slot == raw) ++end;
        slices[slot] = {uint32_t(run), uint32_t(end - run)};
        run = end;
      }
    }
    // Rebuild the zone boxes, each object's bucket and the per-container ranges. Runs on
    // prepare and after a live edit that changes the graph or the buckets - a moved or
    // resized room, a re-aimed door, a re-pinned prop - never on an ordinary frame.
    void bucket_zones(Prepared3D &state) noexcept {
      for(uint16_t slot = 0; slot < state.zone_count; ++slot) {
        auto &zone = state.objects[state.zone_object[slot]];
        zone_bounds(zone, zone.world, zone.zone_low, zone.zone_high);
      }
      for(auto &object:state.objects) {
        // Membership is an explicit pin, so it wins over placement; a room buckets its own
        // box. Placement is measured once here, from the pose the scene simulation holds, so
        // a prop that walks between rooms needs ZoneMember3D to travel with it - the same
        // reason PLAN keeps ZoneMember3D for dynamic actors.
        if(object.membership_object != scene_end)
          object.visibility_slot = state.objects[object.membership_object].zone_slot;
        else if(object.zone_slot != no_zone) object.visibility_slot = object.zone_slot;
        else object.visibility_slot = placement_zone(object.world, state);
      }
      bucket(state, state.draws, state.draw_slices);
      bucket(state, state.rope_draws, state.rope_slices);
      // Pointer state is a billboard index, so it travels with the panel it captured rather
      // than being invalidated: re-bucketing happens on a zone edit, which can land in the
      // middle of a player holding a UI panel down.
      const Entity captured{}, hovered{};
      const bool holding = state.pointer_capture != scene_end, pointing = state.pointer_hover != scene_end;
      const auto captured_entity = holding ? state.objects[state.billboards[state.pointer_capture].object].entity : captured;
      const auto hovered_entity = pointing ? state.objects[state.billboards[state.pointer_hover].object].entity : hovered;
      bucket(state, state.billboards, state.billboard_slices);
      // Billboard slots are addressed by object.sprite_draw / object.ui_draw, so the new
      // positions have to be written back after the sort.
      const auto find=[&](Entity entity) {
        for(size_t index = 0; index < state.billboards.size(); ++index)
          if(state.billboards[index].panel && state.objects[state.billboards[index].object].entity.index()==entity.index() &&
             state.objects[state.billboards[index].object].entity.generation()==entity.generation()) return uint32_t(index);
        return uint32_t(scene_end);
      };
      for(size_t index = 0; index < state.billboards.size(); ++index) {
        auto &object = state.objects[state.billboards[index].object];
        if(state.billboards[index].sprite) object.sprite_draw = uint32_t(index);
        else if(state.billboards[index].decal) object.decal_draw = uint32_t(index);
        else if(state.billboards[index].panel) object.ui_draw = uint32_t(index);
      }
      if(holding) state.pointer_capture = find(captured_entity);
      if(pointing) state.pointer_hover = find(hovered_entity);
      state.zone_buckets_dirty = false;
    }
    void sync_audio(Prepared3D &state) noexcept {
      if(state.audio_objects.empty()) return;
      Camera3DValue listener;
      bool have_listener=false;
      for(const auto &object:state.objects) if(object.alive && object.has_camera && object.camera.active) {
        have_listener=world_camera(object,listener);
        break;
      }
      Vec3D right{};
      if(have_listener) {
        right=vec3d_cross(vec3d_subtract(listener.target,listener.position),listener.up);
        vec3d_normalize(right);
        if(state.has_audio_zones) apply_zone_pass(state,listener);
      }
      for(const auto index:state.audio_objects) {
        const auto &object=state.objects[index];
        if(!object.alive) { state.audio.stop(object.audio_voice);continue; }
        const Vec3D position{object.world.m[3],object.world.m[7],object.world.m[11]};
        float damping=have_listener?1.f:0.f;
        if(have_listener && object.emitter.spatial && state.has_audio_zones) {
          const auto slot=object.membership_object!=scene_end ? state.objects[object.membership_object].zone_slot : placement_zone(object.world,state);
          if(slot!=no_zone && !(state.visible_zones&(1ull<<slot))) {
            const auto &zone=state.objects[state.zone_object[slot]];
            if(zone.alive && zone.has_audio_zone) damping=zone.audio_zone.occlusion_damp;
          }
        }
        state.audio.gain(object.audio_voice,object.emitter,damping,have_listener?seen_offset(listener,position):position,right);
      }
    }

    // Which room a static object was authored inside, by box containment only: the cheapest
    // rule, and the one that can be checked in the editor against the zone wireframe. A prop
    // outside every room stays always visible, so scenes with zones but no placement keep
    // drawing exactly as they did before the component existed.
    static uint16_t placement_zone(const Affine3D &pose, const Prepared3D &state) noexcept {
      const Vec3D point{pose.m[3], pose.m[7], pose.m[11]};
      for(uint16_t slot = 0; slot < state.zone_count; ++slot) {
        const auto &zone = state.objects[state.zone_object[slot]];
        if(point.x >= zone.zone_low[0] && point.x <= zone.zone_high[0] &&
           point.y >= zone.zone_low[1] && point.y <= zone.zone_high[1] &&
           point.z >= zone.zone_low[2] && point.z <= zone.zone_high[2]) return slot;
      }
      return no_zone;
    }
    // The world box a Portal3D is tested against: its opening taken through the entity's pose
    // and one unit deep, so the box is not flat and the frustum test behaves. Shared by the
    // per-frame flood and by zone_debug(), so an authoring overlay cannot disagree with the
    // box the pass actually tested. validate_portal3d ran on prepare and the poll re-runs it on
    // every live edit, so the opening size is finite and positive here.
    static void portal_bounds(const Object3D &object, const Affine3D &pose, float *low, float *high) noexcept {
      const float half_width = object.portal.width * .5f, half_height = object.portal.height * .5f;
      const float ex = std::fabs(affine3d_vector(pose, {half_width, 0, 0}).x) +
                       std::fabs(affine3d_vector(pose, {0, half_height, 0}).x) +
                       std::fabs(affine3d_vector(pose, {0, 0, 1}).x);
      const float ey = std::fabs(affine3d_vector(pose, {half_width, 0, 0}).y) +
                       std::fabs(affine3d_vector(pose, {0, half_height, 0}).y) +
                       std::fabs(affine3d_vector(pose, {0, 0, 1}).y);
      const float ez = std::fabs(affine3d_vector(pose, {half_width, 0, 0}).z) +
                       std::fabs(affine3d_vector(pose, {0, half_height, 0}).z) +
                       std::fabs(affine3d_vector(pose, {0, 0, 1}).z);
      const Vec3D centre{pose.m[3], pose.m[7], pose.m[11]};
      low[0] = centre.x - ex; high[0] = centre.x + ex;
      low[1] = centre.y - ey; high[1] = centre.y + ey;
      low[2] = centre.z - ez; high[2] = centre.z + ez;
    }
    // The part of the view a room is seen through, as x/z and y/z slopes from the eye.
    struct ViewWindow {
      float left, right, bottom, top;
      bool empty() const noexcept { return !(left < right && bottom < top); }
      bool contains(const ViewWindow &other) const noexcept {
        return left <= other.left && right >= other.right && bottom <= other.bottom && top >= other.top;
      }
      ViewWindow clipped(const ViewWindow &other) const noexcept {
        return {std::max(left, other.left), std::min(right, other.right), std::max(bottom, other.bottom), std::min(top, other.top)};
      }
      ViewWindow joined(const ViewWindow &other) const noexcept {
        return {std::min(left, other.left), std::max(right, other.right), std::min(bottom, other.bottom), std::max(top, other.top)};
      }
    };
    struct ViewBasis { Vec3D eye, forward, right, up; float near_plane; };
    // Slopes a box covers, slightly widened. A box reaching the near plane can cover anything.
    static ViewWindow box_window(const ViewBasis &view, const float *low, const float *high) noexcept {
      constexpr float everything = 1e30f, margin = 1e-3f;
      ViewWindow window{everything, -everything, everything, -everything};
      for(unsigned corner = 0; corner < 8; ++corner) {
        const Vec3D p{(corner & 1 ? high : low)[0] - view.eye.x, (corner & 2 ? high : low)[1] - view.eye.y,
                      (corner & 4 ? high : low)[2] - view.eye.z};
        const auto along = [&p](const Vec3D &axis) { return p.x * axis.x + p.y * axis.y + p.z * axis.z; };
        const float depth = along(view.forward);
        if(depth <= view.near_plane) return {-everything, everything, -everything, everything};
        const float x = along(view.right) / depth, y = along(view.up) / depth;
        window = window.joined({x - margin, x + margin, y - margin, y + margin});
      }
      return window;
    }
    // The portal flood. Zones the camera's own room reaches through open doors. Each door narrows
    // the window the next room is seen through, so a door that is in view but not through the doors
    // before it leads nowhere. The result stays conservative: windows are bounding rectangles, and a
    // room reached by several routes keeps their union.
    uint64_t visible_zone_mask(Prepared3D &state, const Camera3DValue &camera) noexcept {
      if(state.zone_links_dirty) { build_zone_graph(state); state.zone_links_dirty = false; }
      if(state.zone_buckets_dirty) bucket_zones(state);
      const Frustum3D frustum(camera);
      // No camera basis means no evidence: draw everything and let set_camera report it.
      if(!frustum.valid()) return ~0ull;
      const Vec3D eye{camera.position.x, camera.position.y, camera.position.z};
      // Each room waits in the ring at most once; it is queued again only when its window grew.
      uint64_t mask = 0, waiting = 0;
      unsigned queue[max_visibility_zones];
      unsigned head = 0, queued = 0;
      ViewWindow windows[max_visibility_zones];
      constexpr ViewWindow whole_view{-1e30f, 1e30f, -1e30f, 1e30f};
      const auto reach=[&](unsigned slot, const ViewWindow &window) {
        const uint64_t bit = 1ull << slot;
        windows[slot] = mask & bit ? windows[slot].joined(window) : window;
        mask |= bit;
        if(waiting & bit) return;
        waiting |= bit;
        queue[(head + queued++) % max_visibility_zones] = slot;
      };
      const auto seed=[&](uint16_t slot) { if(!(mask & (1ull << slot))) reach(slot, whole_view); };
      // An outdoor region marked always_visible is a seed whatever the camera reaches.
      for(uint16_t slot = 0; slot < state.zone_count; ++slot)
        if(state.objects[state.zone_object[slot]].visibility_zone.always_visible) seed(slot);
      // A scene that draws anything with no zone of its own has an area between its rooms that
      // the player can stand in, and no room owns the sightlines from it. Declining a room
      // would then remove geometry the camera can already see past, so such a scene only ever
      // gets the frustum's own answer: zones in view are kept, zones out of view are not.
      const bool open_ground = state.draw_slices[state.zone_count].count ||
                               state.rope_slices[state.zone_count].count ||
                               state.billboard_slices[state.zone_count].count;
      bool inside = false;
      for(uint16_t slot = 0; slot < state.zone_count; ++slot) {
        const auto &zone = state.objects[state.zone_object[slot]];
        if(eye.x < zone.zone_low[0] || eye.x > zone.zone_high[0] ||
           eye.y < zone.zone_low[1] || eye.y > zone.zone_high[1] ||
           eye.z < zone.zone_low[2] || eye.z > zone.zone_high[2]) continue;
        inside = true;
        seed(slot);
      }
      // Nor does a flat camera look through a door from one place.
      if(open_ground || !inside || is_flat(camera)) {
        for(uint16_t slot = 0; slot < state.zone_count; ++slot) {
          const auto &zone = state.objects[state.zone_object[slot]];
          if(frustum.intersects_box({zone.zone_low[0], zone.zone_low[1], zone.zone_low[2]},
                                    {zone.zone_high[0], zone.zone_high[1], zone.zone_high[2]})) mask |= 1ull << slot;
        }
        return mask;
      }
      ViewBasis view{eye, {}, {}, {}, camera.near_plane};
      camera_basis3d(camera, view.forward, view.right, view.up);
      // Loops of rooms can widen a window many times. Past this many visits stop narrowing, which
      // finishes at once and only keeps more rooms.
      for(unsigned visits = 0; queued; ++visits) {
        const auto slot = queue[head];
        head = (head + 1) % max_visibility_zones;
        --queued;
        waiting &= ~(1ull << slot);
        for(auto link = state.link_head[slot]; link != no_link; link = state.links[link].next) {
          const auto &edge = state.links[link];
          if((mask & (1ull << edge.other)) && windows[edge.other].contains(windows[slot])) continue;
          const auto &portal = state.objects[edge.portal];
          if(!portal.portal.open) continue;
          const auto &room = state.objects[state.zone_object[edge.other]];
          if(!frustum.intersects_box({room.zone_low[0], room.zone_low[1], room.zone_low[2]},
                                     {room.zone_high[0], room.zone_high[1], room.zone_high[2]})) continue;
          float door_low[3], door_high[3];
          portal_bounds(portal, portal.render_world, door_low, door_high);
          if(!frustum.intersects_box({door_low[0], door_low[1], door_low[2]},
                                     {door_high[0], door_high[1], door_high[2]})) continue;
          const ViewWindow window = visits < 4 * max_visibility_zones
            ? windows[slot].clipped(box_window(view, door_low, door_high)) : whole_view;
          if(window.empty() || ((mask & (1ull << edge.other)) && windows[edge.other].contains(window))) continue;
          reach(edge.other, window);
        }
      }
      return mask;
    }
    static bool submitted(const Prepared3D &state, size_t object) noexcept {
      const auto slot = state.objects[object].visibility_slot;
      return slot == no_zone || (state.visible_zones & (1ull << slot));
    }
    void select_frame_lights(const Prepared3D &state, FrameValues &frame) const noexcept {
      frame.point_count = 0;
      for(auto &spot : frame.spots) spot.intensity = 0;
      if(state.lamps.empty() && state.effect_lamps.empty()) return;
      select_lamps(state, frame.camera, state.lamps, LightKind3D::Point, frame.points, frame.point_count);
      Light3DValue chosen[max_spot_lights3d];
      size_t count = 0;
      select_lamps(state, frame.camera, state.lamps, LightKind3D::Spot, chosen, count);
      // A flash must not put out a lamp of the level, so effects get what is left.
      if(!state.effect_lamps.empty()) {
        select_lamps(state, frame.camera, state.effect_lamps, LightKind3D::Point, frame.points, frame.point_count);
        select_lamps(state, frame.camera, state.effect_lamps, LightKind3D::Spot, chosen, count);
      }
      for(size_t slot = 0; slot < count; ++slot) {
        const auto &value = chosen[slot];
        frame.spots[slot] = {value.position, value.direction, value.color, value.range, value.intensity, value.angle, value.softness};
      }
    }
    // The renderer has four slots for point lights and four for spot lights, and a level can
    // author dozens of lamps. The four of a kind that reach it are chosen per frame: a light only counts when its zone
    // was submitted this frame and the view volume can reach its area of influence, and the
    // ranking is the renderer's own quadratic falloff evaluated at the closest point of that
    // area to the eye - intensity / (1 + d^2 / range^2), the arithmetic RenderModes'
    // calculateLambert applies, so range matters as much as raw intensity. A lamp the
    // renderer would fade to nothing anyway scores zero and never displaces one it would
    // show. Values arrive already converted, so an unusable light is still an error rather
    // than a lamp that quietly stops existing.
    void select_lamps(const Prepared3D &state, const Camera3DValue &camera, const std::vector<LampValue> &lamps,
                      LightKind3D kind, Light3DValue *points, size_t &count) const noexcept {
      static_assert(max_spot_lights3d == 4, "both kinds of light share this choice");
      const Frustum3D frustum(camera);
      struct Candidate { float score; size_t lamp; };
      Candidate best[4] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}};
      // Adds to the `count` lights that were chosen before.
      const size_t room = 4 - count;
      size_t kept = 0;
      if(!room) return;
      for(size_t entry = 0; entry < lamps.size(); ++entry) {
        const auto &lamp = lamps[entry];
        if(lamp.value.kind != kind) continue;
        if(lamp.object != no_object && (!state.objects[lamp.object].alive || !submitted(state, lamp.object))) continue;
        const auto &value = lamp.value;
        if(value.intensity <= 0) continue;
        const float radius = value.range;
        // The light's influence is a sphere of radius range; its box against the view volume
        // answers "could this lamp touch anything on screen at all". A sphere wholly behind
        // the near plane cannot, which is exactly what this test rejects.
        if(!frustum.intersects_box({value.position.x - radius, value.position.y - radius, value.position.z - radius},
                                   {value.position.x + radius, value.position.y + radius, value.position.z + radius}))
          continue;
        const auto offset = seen_offset(camera, value.position);
        const float distance = std::sqrt(offset.x * offset.x + offset.y * offset.y + offset.z * offset.z);
        const float nearest = std::max(distance - radius, 0.0f);
        const float score = value.intensity / (1.0f + (nearest * nearest) / (radius * radius));
        if(score <= 0) continue;
        if(kept == room && score <= best[room - 1].score) continue;
        // best stays sorted strongest first, so the fourth place is the one that goes.
        size_t place = kept < room ? kept : room - 1;
        while(place > 0 && best[place - 1].score < score) { best[place] = best[place - 1]; --place; }
        best[place] = {score, entry};
        if(kept < room) ++kept;
      }
      for(size_t slot = 0; slot < kept; ++slot) points[count++] = lamps[best[slot].lamp].value;
    }
    // Copies the shown part of a guard-band render frame to a screen-sized surface.
    static void crop(const blit::Surface &view, blit::Surface &screen) noexcept {
      for(int row = 0; row < screen.bounds.h; ++row)
        std::memcpy(screen.data + size_t(row) * screen.row_stride, view.data + size_t(row) * view.row_stride,
                    size_t(screen.bounds.w) * 2);
    }
  };

  Scene3D::Scene3D() : Scene3D(Scene3DConfig{}) {}
  Scene3D::Scene3D(const Scene3DConfig &config) : impl_(new Impl(std::make_shared<Scene3DSession>(config))) {}
  Scene3D::Scene3D(std::shared_ptr<Scene3DSession> session)
    : impl_(new Impl(session ? std::move(session) : std::make_shared<Scene3DSession>(Scene3DConfig{}))) {}
  Scene3D::~Scene3D() {
    // A render thread may still be executing a packet against this view's renderer handles.
    const auto session = impl_->session;
    thread_detail::Lock lock(session->mutex);
    impl_.reset();
  }
  std::shared_ptr<Scene3DSession> Scene3D::session() const noexcept { return impl_->session; }
  const Scene3DConfig &Scene3D::config() const noexcept { return impl_->session->config; }
  bool Scene3D::set_mipmaps(bool enabled) noexcept {
    auto &session = *impl_->session;
    thread_detail::Lock renderer_lock(session.mutex);
    if(!session.renderer) session.config.renderer.mipmaps = enabled;
    return session.config.renderer.mipmaps == enabled;
  }
  void Scene3D::set_render_transform_sampler(SceneTransformSampler3D sampler) noexcept {impl_->render_sampler=sampler;}
  void Scene3D::set_upscale_filter(UpscaleFilter3D filter) noexcept { impl_->upscale_filter = filter; }
  UpscaleFilter3D Scene3D::upscale_filter() const noexcept { return impl_->upscale_filter; }

  bool Scene3D::prepare(const SceneDocument &doc, std::shared_ptr<ProjectAssets> assets, SceneError &error,
                        bool require_camera, const SceneDocument *catalogue, std::shared_ptr<const void> retained) {
    struct ErrorAttempt {
      SceneError &source, &destination;
      ~ErrorAttempt() { destination = source; }
    } error_attempt{error, impl_->error};
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    impl_->staged.reset();
    auto &session = *impl_->session;
    session.prune();
    try {
      if(!assets) return fail_scene(error, doc, nullptr, "3D scene requires a project asset generation");
      if(!config().max_objects || !config().max_draws || !config().max_catch_up_steps)
        return fail_scene(error, doc, nullptr, "invalid Scene3D bounded configuration");
      if(doc.objects().size() > config().max_objects)
        return fail_scene(error, doc, nullptr, "3D scene exceeds the configured object budget");
      auto state = std::make_unique<Prepared3D>();
      state->cpu = std::make_shared<CpuResources>();
      state->cpu->assets = std::move(assets);
      state->objects.reserve(config().max_objects);
      state->entities.reserve(config().max_objects);
      state->draws.reserve(config().max_draws);
      state->selected.reserve(config().max_draws);
      state->rope_draws.reserve(config().max_draws);
      state->document_objects.resize(doc.objects().size(),scene_end);
      state->hierarchy.reserve(config().max_objects);state->hierarchy_path.reserve(config().max_objects);
      state->hierarchy_marks.reserve(config().max_objects);state->hierarchy_parents.reserve(config().max_objects);
      state->zones.reserve(8);
      state->billboards.reserve(config().max_draws);state->selected_billboards.reserve(config().max_draws);
      uint32_t cameras = 0, directionals = 0, visibility_zones = 0, portals = 0, trigger_count = 0;
      Error3D resource_error = Error3D::None;
      // A snapshot from another asset generation could hold assets a reload has since replaced.
      const auto *previous = static_cast<const CpuResources *>(retained.get());
      if(previous && previous->assets != state->cpu->assets) previous = nullptr;
      // Each name resolves once per prepare, from the snapshot when it has it.
      const auto named = [](auto &names, const auto *earlier, std::string_view name, auto load) {
        if(const auto found = names.find(name); found != names.end()) return found->second;
        if(earlier)
          if(const auto found = earlier->find(name); found != earlier->end())
            return names.emplace(std::string(name), found->second).first->second;
        return names.emplace(std::string(name), load()).first->second;
      };
      // Prepare one Animator3D: load its two rig files, convert the skeleton into the shape the
      // palette pass reads with its inverse binds already resolved, and create one dynamic mesh per
      // primitive of the mesh being deformed. A dynamic mesh numbers only the vertices its primitive
      // references, so that primitive's index list is renumbered into the compact range here - once
      // per scene load, never on a frame. Everything the skinning pass will touch is sized by the
      // time this returns, which is what lets update() allocate nothing.
      const auto prepare_rig = [&](const SceneDocument &doc, const SceneObject &source, Object3D &staged,
                                   const std::shared_ptr<const MeshAsset3D> &asset) -> bool {
        const auto skeleton = named(state->cpu->skeleton_names, previous ? &previous->skeleton_names : nullptr,
                                    staged.animator.skeleton,
                                    [&] { return state->cpu->assets->skeleton3d(staged.animator.skeleton); });
        retain_unique(state->cpu->skeletons, skeleton);
        const auto animations = named(state->cpu->animation_names, previous ? &previous->animation_names : nullptr,
                                      staged.animator.animations,
                                      [&] { return state->cpu->assets->animation3d(staged.animator.animations); });
        retain_unique(state->cpu->animations, animations);
        // skin is parallel to vertices, so the rows line up with the vertices the mesh draws.
        if(asset->skin.size() != asset->vertices.size())
          return fail_scene(error, doc, &source, "skinned .mesh.json needs one skin entry per vertex");
        // A skin row naming a bone the skeleton does not have would index past the end of the
        // palette, so it is refused rather than clamped: clamping quietly binds a limb to a
        // different bone and the mesh then deforms somewhere else.
        uint8_t highest_bone = 0;
        for(const auto &row : asset->skin) highest_bone = std::max(highest_bone, std::max(row.bones[0], row.bones[1]));
        if(size_t(highest_bone) >= skeleton->bones.size()) {
          const std::string reason = "mesh skin names a bone the skeleton does not have (bone " +
                                     std::to_string(highest_bone) + ", skeleton has " +
                                     std::to_string(skeleton->bones.size()) + ")";
          return fail_scene(error, doc, &source, reason.c_str());
        }
        auto rig = std::make_shared<SkinnedRig3D>();
        rig->renderer = session.renderer.get();
        rig->object = uint32_t(state->objects.size() - 1);
        rig->skeleton = skeleton;
        rig->animations = animations;
        rig->asset = asset;
        rig->bones.reserve(skeleton->bones.size());
        for(const auto &bone : skeleton->bones) {
          SkeletonBone3D entry;
          entry.parent = bone.parent;
          entry.rest = bone.rest;
          // An authored bind matrix is copied and flagged so the palette pass never inverts. Deriving
          // it instead would cost one matrix inversion per bone per frame, forever, for a number that
          // never changes.
          entry.has_inverse_bind = bone.has_bind;
          for(unsigned index = 0; index < 12; ++index) entry.inverse_bind.m[index] = bone.bind[index];
          rig->bones.push_back(entry);
        }
        rig->palette.resize(rig->bones.size());
        rig->player.set_skeleton(rig->bones.data(), rig->bones.size());
        uint32_t skinned_vertices = 0;
        CompactPrimitive3D packed;
        rig->targets.reserve(asset->primitives.size());
        for(size_t primitive = 0; primitive < asset->primitives.size(); ++primitive) {
          auto &target = rig->targets.emplace_back();
          const auto &indices = asset->primitives[primitive].indices;
          const auto bone = asset->skin[indices.front()].bones[0];
          // UV scrolling mutates a mesh's UV range and must remain private to this entity.
          if(!staged.has_uv_scroll && rigid_bind_supported(rig->bones[bone]) &&
             std::all_of(indices.begin(), indices.end(), [&](uint32_t index) {
               const auto &row = asset->skin[index];
               return row.bones[0] == bone && row.weights[1] == 0;
             })) {
            target.rigid_bone = bone;
            continue;
          }
          packed.pack(*asset, primitive, &target.gather);
          target.position.resize(target.gather.size());
          target.normal.resize(target.gather.size());
          target.weight.reserve(target.gather.size());
          for(const auto index : target.gather) target.weight.push_back(skin_weight_01(asset->skin[index].weights[0]));
          target.mesh = session.renderer->create_dynamic_mesh(packed.view(staged.has_uv_scroll), resource_error);
          if(!target.mesh) return fail_scene(error, doc, &source, error_text(resource_error));
          skinned_vertices += uint32_t(target.gather.size());
        }
        // The rig is pushed before the checks below can fail, because it owns renderer handles and
        // ~Prepared3D is what releases them; a failed prepare throws the whole staged scene away.
        state->rigs.push_back(rig);
        if(const char *reason = follow_animator(*rig, staged.animator, nullptr)) return fail_scene(error, doc, &source, reason);
        if(state->rigs.size() > config().max_animators)
          return fail_scene(error, doc, &source, "Animator3D components exceed the configured rig budget");
        if(state->skinned_total + skinned_vertices > config().max_skinned_vertices) {
          const std::string reason = "Animator3D skinned vertices exceed the configured budget (" +
                                     std::to_string(state->skinned_total + skinned_vertices) + " of " +
                                     std::to_string(config().max_skinned_vertices) + "); at 1 GHz budget about "
                                     "1,300 skinned vertices per 1 ms of frame time";
          return fail_scene(error, doc, &source, reason.c_str());
        }
        state->skinned_total += skinned_vertices;
        state->cpu->rig_bytes += rig_cost(*rig);
        staged.rig = rig.get();
        return true;
      };
      std::vector<const detail::NativeCueClip *> audio_clips;
      const auto enough_particles=[&](const SceneDocument &source_doc,const SceneObject &source) {
        const auto &room=state->effects.room();
        const size_t wanted=state->particles.capacity()+room.particles;
        std::string reason;
        if(wanted>config().max_particles)
          reason="The effects of this scene need room for "+std::to_string(wanted)+" particles at once and a scene has room for "+
            std::to_string(config().max_particles)+". Lower their amount, rate, lifetime or copies, or raise Scene3DConfig::max_particles";
        else if(room.images>1024 || room.meshes>1024) reason="The effects of this scene show too many pictures or meshes at once. Lower their amount or copies";
        else if(room.mesh_triangles>4096)
          reason="The see-through meshes of this scene's effects have "+std::to_string(room.mesh_triangles)+
            " triangles at once and the limit is 4096. Use simpler meshes or fewer particles, or make them solid: full opacity and no glow";
        return reason.empty() || fail_scene(error,source_doc,&source,reason.c_str());
      };
      auto stage_object = [&](const SceneDocument &source_doc, size_t index) {
        const auto &source = source_doc.objects()[index];
        Object3D object;
        object.document_index = static_cast<uint32_t>(index);
        if(!read_object(source_doc, source, object, error)) return false;
        bool surrounding=false;
        const auto stage_part=[&](auto &parts,auto validate) {
          typename std::decay_t<decltype(parts)>::value_type part;
          bool present=false;
          if(!source_doc.decode(source,part.value,present,error)) return false;
          if(!present) return true;
          if(const char *reason=validate(part.value)) return fail_scene(error,source_doc,&source,reason);
          surrounding=true;
          if constexpr(std::is_same_v<std::decay_t<decltype(part.value)>,Sky3D>) {
            const auto load=[&](const char (&path)[path_field_size],GpuTexture::SkyUse use) {
              if(!*path) return true;
              if(!session.ensure(resource_error) || !session.sky_image(*state,previous,path_text(path),use,resource_error)) return false;
              state->renderer=session.renderer.get();
              return true;
            };
            if(!load(part.value.picture,GpuTexture::SkyUse::Picture) || !load(part.value.cloud_picture,GpuTexture::SkyUse::Clouds))
              return fail_scene(error,source_doc,&source,error_text(resource_error));
          }
          if(source.prefab) return true;
          part.object=static_cast<uint32_t>(state->objects.size());
          parts.push_back(part);
          using Component=std::decay_t<decltype(part.value)>;
          if constexpr(std::is_same_v<Component,Water3D> || std::is_same_v<Component,LightBeam3D>) {
            if(!object.has_transform) return fail_scene(error,source_doc,&source,"Water3D and LightBeam3D require Transform3D on the same entity");
            return !std::is_same_v<Component,Water3D> || parts.size()<=max_water3d ||
              fail_scene(error,source_doc,&source,"At most 4 Water3D components are supported");
          } else if constexpr(std::is_same_v<Component,RoundShadow3D>) {
            if(!object.has_transform) return fail_scene(error,source_doc,&source,"RoundShadow3D requires Transform3D on the same entity");
            return parts.size()<=config().renderer.max_round_shadows ||
              fail_scene(error,source_doc,&source,"RoundShadow3D components exceed the renderer's max_round_shadows");
          } else {
            if(!object.has_camera && object.parent_document!=scene_end)
              return fail_scene(error,source_doc,&source,"Sky3D, Fog3D and Weather3D need a camera or a root entity");
            return parts.size()==1 || fail_scene(error,source_doc,&source,"Only one Sky3D, one Fog3D and one Weather3D are allowed in a scene");
          }
        };
        if(!state->surroundings.each(stage_part)) return false;
        const bool relevant = surrounding || object.has_transform || object.has_mesh || object.has_camera || object.has_light || object.has_motion ||
          object.has_parent || object.has_rigid_body || object.has_collider || object.has_velocity || object.has_joint || object.has_rope || object.has_zone || object.has_sprite || object.has_ui ||
          object.has_visibility_zone || object.has_portal || object.has_membership || object.has_lod ||
          object.has_controller || object.has_trigger || object.has_decal || object.has_post_fx || object.has_particles || object.has_effect;
        if(!source.prefab && relevant) {
        if(object.has_visibility_zone && ++visibility_zones > max_visibility_zones)
          return fail_scene(error, source_doc, &source, "at most 64 Zone3D components are supported");
        if(object.has_portal) ++portals;
          if(object.has_camera && object.camera.active && ++cameras > 1)
            return fail_scene(error, source_doc, &source, "at most one active Camera3D is supported");
          if(object.has_light && object.light.enabled && object.light.kind == LightKind3D::Directional &&
             ++directionals > 1)
            return fail_scene(error, source_doc, &source, "at most one enabled directional Light3D is supported");
          state->objects.push_back(object);
          state->document_objects[index]=static_cast<uint32_t>(state->objects.size()-1);
          if(object.has_uv_scroll) state->uv_objects.push_back(state->document_objects[index]);
          if(object.has_ragdoll) state->limp_controls.push_back({state->document_objects[index]});
          if(object.has_particles) {
            ParticleEmitter3D value;
            bool present=false;
            if(!source_doc.decode(source,value,present,error)) return false;
            if(!state->particles.add(state->document_objects[index],value))
              return fail_scene(error,source_doc,&source,"ParticleEmitter3D settings give particles that are too large, fast or long-lived");
            if(!enough_particles(source_doc,source)) return false;
          }
          if(object.has_audio_zone) state->has_audio_zones=true;
          if(object.has_post_fx) {
            const auto slot=state->document_objects[index];
            if(!object.has_camera) {
              if(state->root_post_fx!=scene_end)
                return fail_scene(error,source_doc,&source,"Only one root PostFx3D is allowed");
              state->root_post_fx=slot;
            }
            state->post_fx_objects.push_back(slot);
          }
        }
        if(object.has_effect) {
          Vfx3D value;
          bool present=false;
          if(!source_doc.decode(source,value,present,error)) return false;
          std::shared_ptr<const detail::EffectAsset3D> effect;
          if(*value.asset) {
            effect=named(state->cpu->effect_names,previous?&previous->effect_names:nullptr,value.asset,
                         [&]{return detail::load_effect3d(*state->cpu->assets,value.asset);});
            state->cpu->retain(*effect);
          }
          if(!source.prefab) {
            state->effects.add(state->document_objects[index],value,std::move(effect));
            if(!enough_particles(source_doc,source)) return false;
            // Solid meshes are ordinary instances, one for every piece that can fly at once.
            const bool made=state->effects.each_piece([&](auto &piece,const auto &mesh) {
              if(!session.ensure(resource_error)) return false;
              state->renderer=session.renderer.get();
              const auto geometry=session.mesh(mesh,piece.primitive,resource_error);
              if(!geometry) return false;
              if(std::find(state->meshes.begin(),state->meshes.end(),geometry)==state->meshes.end()) state->meshes.push_back(geometry);
              if(const auto &material=mesh->primitives[piece.primitive].material) {
                piece.color=material->color;
                if(material->texture) {
                  const auto texture=session.texture(material->texture,resource_error);
                  if(!texture) return false;
                  retain_unique(state->textures,texture);
                  piece.texture=texture->handle;
                }
              }
              piece.instance=state->renderer->create_instance(geometry->handle,piece.texture,resource_error);
              return bool(piece.instance);
            });
            if(!made) return fail_scene(error,source_doc,&source,error_text(resource_error));
          }
        }
        if(object.has_emitter && *object.emitter.clip) {
          const std::string_view path=object.emitter.clip;
          const bool first=state->cpu->audio_names.find(path)==state->cpu->audio_names.end();
          const auto clip=named(state->cpu->audio_names,previous?&previous->audio_names:nullptr,path,[&] {
            try {
              return std::make_shared<const detail::NativeCueClip>(detail::load_native_wav(*state->cpu->assets,path));
            } catch(const std::runtime_error &failure) { throw ProjectAssetError(path,failure.what()); }
          });
          if(first) {
            state->cpu->audio_bytes+=sizeof(*clip)+clip->samples.capacity()*sizeof(int16_t);
            if(state->cpu->audio_bytes>ProjectAssets::asset_limit)
              return fail_scene(error,source_doc,&source,"Prepared AudioEmitter3D clips exceed the PCM size limit");
          }
          if(!source.prefab) {
            state->objects.back().audio_voice=uint32_t(audio_clips.size());
            state->audio_objects.push_back(state->document_objects[index]);
            audio_clips.push_back(clip.get());
          }
        }
        if(object.has_sprite && *object.sprite.asset) {
          auto sprite=named(state->cpu->sprite_names,previous?&previous->sprite_names:nullptr,object.sprite.asset,
                            [&]{return state->cpu->assets->sprite3d(object.sprite.asset);});
          retain_unique(state->cpu->sprites3d,sprite);retain_unique(state->cpu->sprites,sprite->sprite);
          retain_unique(state->cpu->images,sprite->sprite->image);
          detail::SceneBillboard3D draw;draw.object=state->objects.size()-1;draw.sprite=sprite;
          if(!detail::select_sprite_clip(draw,object.sprite.clip)) return fail_scene(error,source_doc,&source,"Unknown Sprite3D clip");
          if(!session.ensure(resource_error)) return fail_scene(error,source_doc,&source,error_text(resource_error));
          state->renderer=session.renderer.get();
          auto texture=session.billboard_texture(sprite->texture,sprite,{},resource_error);
          if(!texture) return fail_scene(error,source_doc,&source,error_text(resource_error));
          retain_unique(state->textures,texture);draw.texture=texture->handle;
          if(!source.prefab) {
            if(state->billboards.size()+state->draws.size()>=config().max_draws) return fail_scene(error,source_doc,&source,"3D scene exceeds its billboard draw budget");
            draw.handle=state->renderer->create_billboard(draw.texture,resource_error);
            if(!draw.handle) return fail_scene(error,source_doc,&source,error_text(resource_error));
            state->objects.back().sprite_draw=uint32_t(state->billboards.size());state->billboards.push_back(std::move(draw));
          }
        } else if(object.has_sprite && *object.sprite.clip) return fail_scene(error,source_doc,&source,"Sprite3D clip needs an asset");
        if(object.has_ui && *object.ui.asset) {
          auto layout=state->cpu->assets->json(object.ui.asset);retain_unique(state->cpu->ui_layouts,layout);
          detail::SceneBillboard3D draw;draw.object=state->objects.size()-1;draw.panel=std::make_unique<WorldUiPanel>();
          if(!draw.panel->load(*state->cpu->assets,object.ui.asset)) return fail_scene(error,source_doc,&source,draw.panel->last_error().c_str());
          if(!session.ensure(resource_error)) return fail_scene(error,source_doc,&source,error_text(resource_error));
          state->renderer=session.renderer.get();
          auto texture=session.billboard_texture(draw.panel->texture(),{},{},resource_error);
          if(!texture) return fail_scene(error,source_doc,&source,error_text(resource_error));
          retain_unique(state->textures,texture);draw.texture=texture->handle;
          if(!source.prefab) {
            if(state->billboards.size()+state->draws.size()>=config().max_draws) return fail_scene(error,source_doc,&source,"3D scene exceeds its billboard draw budget");
            draw.handle=state->renderer->create_billboard(draw.texture,resource_error);
            if(!draw.handle) return fail_scene(error,source_doc,&source,error_text(resource_error));
            state->objects.back().ui_draw=uint32_t(state->billboards.size());state->billboards.push_back(std::move(draw));
          }
        }
        // A decal is the same billboard quad as a sprite, but placed by the entity instead of turned
        // toward the camera, and with the image's own alpha as coverage. The image loads with the
        // scene, so a spawned decal that reuses an already loaded image costs one billboard slot.
        if(object.has_decal && *object.decal.texture) {
          auto image=named(state->cpu->decal_names,previous?&previous->decal_names:nullptr,object.decal.texture,
                           [&]{return state->cpu->assets->decal3d(object.decal.texture);});
          retain_unique(state->cpu->decals3d,image);
          detail::SceneBillboard3D draw;draw.object=state->objects.size()-1;draw.decal=image;
          if(!session.ensure(resource_error)) return fail_scene(error,source_doc,&source,error_text(resource_error));
          state->renderer=session.renderer.get();
          auto texture=session.billboard_texture(image->texture,{},image,resource_error);
          if(!texture) return fail_scene(error,source_doc,&source,error_text(resource_error));
          retain_unique(state->textures,texture);draw.texture=texture->handle;
          if(!source.prefab) {
            if(state->billboards.size()+state->draws.size()>=config().max_draws) return fail_scene(error,source_doc,&source,"3D scene exceeds its billboard draw budget");
            draw.handle=state->renderer->create_billboard(draw.texture,resource_error);
            if(!draw.handle) return fail_scene(error,source_doc,&source,error_text(resource_error));
            state->objects.back().decal_draw=uint32_t(state->billboards.size());state->billboards.push_back(std::move(draw));
          }
        }
        if(!object.has_mesh || !*object.mesh.mesh) return true;
        // A cheaper mesh has to be loaded and uploaded before it is ever needed, so every
        // Lod3D level is prepared here: no file is read and nothing is allocated on a frame
        // that swaps between them. A level that names no new path, or one that names the
        // path the previous level already draws, is dropped - it would upload the same mesh
        // twice and draw the same thing - and the level below it keeps being drawn past that
        // level's distance instead.
        std::array<std::string_view, 3> level_paths{std::string_view(object.mesh.mesh), std::string_view(), std::string_view()};
        if(object.has_lod) {
          if(*object.lod.mesh_1) level_paths[1] = object.lod.mesh_1;
          if(*object.lod.mesh_2) level_paths[2] = object.lod.mesh_2;
        }
        std::array<std::shared_ptr<const MeshAsset3D>, 3> level_assets{named(state->cpu->mesh_names, previous ? &previous->mesh_names : nullptr, object.mesh.mesh,
                                [&] { return state->cpu->assets->mesh3d(object.mesh.mesh); }), nullptr, nullptr};
        retain_unique(state->cpu->meshes, level_assets[0]);
        std::array<uint8_t, 2> kept{{0, 0}};
        uint8_t kept_count = 0;
        for(uint8_t level = 1; level < 3; ++level) {
          if(level_paths[level].empty() || level_paths[level] == level_paths[level - 1]) continue;
          // A missing or unusable level mesh throws out of assets->mesh3d and is reported by
          // prepare's own handler, the same way a missing MeshRenderer3D::mesh is.
          auto asset = named(state->cpu->mesh_names, previous ? &previous->mesh_names : nullptr, level_paths[level],
                             [&] { return state->cpu->assets->mesh3d(level_paths[level]); });
          retain_unique(state->cpu->meshes, asset);
          level_assets[level] = asset;
          kept[kept_count++] = level;
        }
        if(!source.prefab) {
          state->objects.back().mesh_asset=level_assets[0].get();
          state->objects.back().mesh_levels[0]=level_assets[0].get();
          for(uint8_t slot = 0; slot < kept_count; ++slot) {
            const auto level = kept[slot];
            const float distance = level == 1 ? object.lod.dist_1 : object.lod.dist_2;
            state->objects.back().lod_dist2[slot] = distance * distance;
            state->objects.back().lod_field[slot] = level == 1 ? 0 : 1;
            state->objects.back().mesh_levels[slot + 1] = level_assets[level].get();
          }
          state->objects.back().lod_count = kept_count;
        }
        const auto mesh_asset = level_assets[0];
        auto override_material = *object.mesh.material ?
          named(state->cpu->material_names, previous ? &previous->material_names : nullptr, object.mesh.material,
                [&] { return state->cpu->assets->material3d(object.mesh.material); }) : nullptr;
        state->cpu->retain(override_material);
        if(!session.ensure(resource_error)) return fail_scene(error, source_doc, &source, error_text(resource_error));
        state->renderer = session.renderer.get();
        // A texture named here is loaded with the scene, so switching to it at runtime never reads a file.
        if(*object.mesh.texture) {
          const auto named_texture = session.named_texture(*state, previous, path_text(object.mesh.texture), resource_error);
          if(!named_texture) return fail_scene(error, source_doc, &source, error_text(resource_error));
          if(!source.prefab) state->objects.back().named_texture = named_texture->handle;
        }
        if(object.mesh.reflection > ReflectionLook3D::None) {
          const auto image = object.mesh.reflection == ReflectionLook3D::Picture ?
            session.named_image(*state, previous, path_text(object.mesh.reflection_picture)) : nullptr;
          const auto reflection = session.reflection(*state, object.mesh.reflection, image, resource_error);
          if(!reflection) return fail_scene(error, source_doc, &source, error_text(resource_error));
          if(!source.prefab) state->objects.back().reflection = reflection->handle;
        }
        // A primitive's own appearance: its material's texture, colour and reflection.
        const auto dress = [&](Draw3D &draw, const MaterialAsset3D &material) {
          draw.color = material.color;
          if(material.texture) {
            const auto texture = session.texture(material.texture, resource_error);
            if(!texture) return false;
            retain_unique(state->textures, texture);
            draw.texture = texture->handle;
          }
          if(material.reflection.look != ReflectionLook3D::None) {
            const auto reflection = session.reflection(*state, material.reflection.look, material.reflection_picture, resource_error);
            if(!reflection) return false;
            draw.reflection = {reflection->handle, material.reflection.strength, material.reflection.tint};
          }
          return true;
        };
        Transform3DValue transform;
        if(const auto *reason = to_transform3d_value(object.transform, transform)) return fail_scene(error, source_doc, &source, reason);
        // An Animator3D deforms the nearest mesh of this entity only. A Lod3D level keeps drawing
        // its own mesh as authored, which is the point of a cheaper level: a distant character
        // stops deforming rather than paying the full skinning bill at every distance. Naming a
        // skinned mesh as a level is legal - it simply draws in its rest pose from that distance.
        if(!source.prefab && object.has_animator && !prepare_rig(source_doc, source, state->objects.back(), level_assets[0]))
          return false;
        // Each kept level contributes its own instances for the primitives it has, so a level
        // with fewer primitives simply stops contributing there and the level below it keeps
        // drawing those parts. A draw therefore covers the range of selected levels for which
        // it is the mesh to draw, which is one comparison against the object's chosen level.
        for(size_t primitive = 0; primitive < level_assets[0]->primitives.size(); ++primitive) {
          const auto *rig = source.prefab ? nullptr : state->objects.back().rig;
          const auto *target = rig ? &rig->targets[primitive] : nullptr;
          const Mesh3D dynamic_mesh = target ? target->mesh : Mesh3D{};
          const bool rigid = target && target->rigid_bone != SkinnedRig3D::no_rigid_bone;
          std::shared_ptr<GpuMesh> gpu_mesh;
          if(!dynamic_mesh) {
            gpu_mesh = session.mesh(level_assets[0], primitive, resource_error, object.has_uv_scroll && !source.prefab, rigid);
            if(!gpu_mesh) return fail_scene(error, source_doc, &source, error_text(resource_error));
            if(std::find(state->meshes.begin(), state->meshes.end(), gpu_mesh) == state->meshes.end()) state->meshes.push_back(gpu_mesh);
          }
          const auto material = override_material ? override_material : mesh_asset->primitives[primitive].material;
          state->cpu->retain(mesh_asset->primitives[primitive].material);
          Draw3D draw{state->objects.size() - 1};
          if(material && !dress(draw, *material)) return fail_scene(error, source_doc, &source, error_text(resource_error));
          if(source.prefab) continue;
          if(state->draws.size()+state->billboards.size()>=config().max_draws) return fail_scene(error, source_doc, &source, "3D scene exceeds the configured primitive draw budget");
          const auto &staged = state->objects.back();
          const auto mesh_handle = dynamic_mesh ? dynamic_mesh : gpu_mesh->handle;
          if(rigid) draw.bone_pose = &target->rigid_pose;
          draw.instance = state->renderer->create_instance(mesh_handle, draw_texture(staged, draw), resource_error);
          if(object.has_uv_scroll) draw.scroll_mesh=mesh_handle;
          if(!draw.instance) return fail_scene(error, source_doc, &source, error_text(resource_error));
          draw.options_version = staged.options_version;
          const size_t base_index = state->draws.size();
          state->draws.push_back(draw);
          // Creation applies the whole appearance, including the shadow flag, because the
          // per-frame loop below only re-applies it once MeshRenderer3D actually changes.
          if((!rigid && !state->renderer->set_transform(draw.instance, transform, resource_error)) ||
             !state->renderer->set_material(draw.instance, draw_texture(staged, draw), draw_color(staged, draw), resource_error) ||
             !state->renderer->set_cast_shadows(draw.instance, object.mesh.cast_shadows, resource_error) ||
             !state->renderer->set_render_options(draw.instance, render_options(staged, draw), resource_error))
            return fail_scene(error, source_doc, &source, error_text(resource_error));
          // A level mesh with fewer primitives than the nearest mesh leaves those primitives to
          // the nearest mesh at that distance rather than dropping part of the object: the base
          // draw simply keeps covering the level the missing one would have drawn.
          uint8_t base_mask = 1;
          for(uint8_t slot = 0; slot < kept_count; ++slot) {
            const auto &level_asset = level_assets[kept[slot]];
            if(primitive >= level_asset->primitives.size()) { base_mask |= uint8_t(1u << (slot + 1)); continue; }
            if(state->draws.size()+state->billboards.size()>=config().max_draws)
              return fail_scene(error, source_doc, &source, "3D scene exceeds the configured primitive draw budget");
            auto level_mesh = session.mesh(level_asset, primitive, resource_error, object.has_uv_scroll);
            if(!level_mesh) return fail_scene(error, source_doc, &source, error_text(resource_error));
            if(std::find(state->meshes.begin(), state->meshes.end(), level_mesh) == state->meshes.end()) state->meshes.push_back(level_mesh);
            // An explicit MeshRenderer3D::material overrides every level's primitives, exactly
            // as it overrides the nearest mesh's; otherwise each level's own material applies,
            // so a cheaper mesh may carry a cheaper material.
            const auto level_material = override_material ? override_material : level_asset->primitives[primitive].material;
            state->cpu->retain(level_asset->primitives[primitive].material);
            Draw3D level_draw{state->objects.size() - 1};
            if(level_material && !dress(level_draw, *level_material)) return fail_scene(error, source_doc, &source, error_text(resource_error));
            level_draw.instance = state->renderer->create_instance(level_mesh->handle, draw_texture(staged, level_draw), resource_error);
            if(object.has_uv_scroll) level_draw.scroll_mesh=level_mesh->handle;
            if(!level_draw.instance) return fail_scene(error, source_doc, &source, error_text(resource_error));
            level_draw.options_version = staged.options_version;
            level_draw.lod_mask = uint8_t(1u << (slot + 1));
            state->draws.push_back(level_draw);
            if(!state->renderer->set_transform(level_draw.instance, transform, resource_error) ||
               !state->renderer->set_material(level_draw.instance, draw_texture(staged, level_draw), draw_color(staged, level_draw), resource_error) ||
               !state->renderer->set_cast_shadows(level_draw.instance, object.mesh.cast_shadows, resource_error) ||
               !state->renderer->set_render_options(level_draw.instance, render_options(staged, level_draw), resource_error))
              return fail_scene(error, source_doc, &source, error_text(resource_error));
          }
          // push_back may have reallocated, so the base draw is addressed by index again.
          state->draws[base_index].lod_mask = base_mask;
        }
        return true;
      };
      for(size_t index = 0; index < doc.objects().size(); ++index)
        if(!stage_object(doc, index)) return false;
      if(catalogue && catalogue != &doc) {
        if(catalogue->objects().size() > config().max_objects)
          return fail_scene(error, *catalogue, nullptr, "3D catalogue exceeds the configured object budget");
        for(size_t index = 0; index < catalogue->objects().size(); ++index)
          if(catalogue->objects()[index].prefab && !stage_object(*catalogue, index)) return false;
      }
      // A zone reference resolves through the document index, the same way Parent3D does,
      // so a portal may name a zone that appears later in the file.
      const auto resolve_zone_reference=[&](uint32_t document_target,const SceneObject &source,uint32_t &object_target)->bool {
        object_target=scene_end;
        if(document_target==scene_end) return true;
        if(document_target>=state->document_objects.size() || state->document_objects[document_target]==scene_end ||
           !state->objects[state->document_objects[document_target]].has_visibility_zone)
          return fail_scene(error,doc,&source,"Zone3D reference needs a Zone3D entity in the same scene");
        object_target=state->document_objects[document_target];
        return true;
      };
      for(auto &object:state->objects) {
        if(object.parent_document==scene_end) continue;
        if(object.parent_document>=state->document_objects.size() || state->document_objects[object.parent_document]==scene_end ||
           !state->objects[state->document_objects[object.parent_document]].has_transform)
          return fail_scene(error,doc,&doc.objects()[object.document_index],"Parent3D needs a Transform3D entity in the same scene");
        object.parent_object=state->document_objects[object.parent_document];
      }
      // Only objects that actually hold a link index into this file, mirroring how the
      // Parent3D pass above reads parent_document.
      for(auto &object:state->objects) {
        const bool linked=object.membership_document!=scene_end ||
          (object.has_portal && (object.portal_a_document!=scene_end || object.portal_b_document!=scene_end));
        if(!linked) continue;
        const auto &source=doc.objects()[object.document_index];
        if(!resolve_zone_reference(object.membership_document,source,object.membership_object)) return false;
        if(!object.has_portal) continue;
        if(!resolve_zone_reference(object.portal_a_document,source,object.portal_a_object) ||
           !resolve_zone_reference(object.portal_b_document,source,object.portal_b_object)) return false;
        // Authored handles are not decoded into the component (SceneDocument leaves Entity
        // fields invalid), so a room named on both sides is caught here on the document links.
        if(object.portal_a_object!=scene_end && object.portal_a_object==object.portal_b_object)
          return fail_scene(error,doc,&source,"Portal3D needs two different zones");
      }
      state->hierarchy_marks.resize(state->objects.size(),0);
      state->stale_poses.assign(state->objects.size(),1);
      state->polls.resize(state->objects.size());
      size_t polled_count=0;
      for(size_t index=0;index<state->objects.size();++index) {
        auto &object=state->objects[index];
        polled_count+=object.has_parent;
        each_component(object,[&](bool prepared,const auto &) { polled_count+=prepared; });
        if(object.has_motion) state->motion_objects.push_back(uint32_t(index));
      }
      state->polled.reserve(polled_count);
      if(!hierarchy_values(*state)) return fail_scene(error,doc,nullptr,"Parent3D hierarchy has a cycle or unrepresentable affine transform");
      // The collider and trigger tables spatial queries and the overlap pass walk, plus the storage
      // their state lives in, all sized here so a frame allocates nothing. A hull Collider3D's
      // vertices are resolved now too: a poll cannot read a file, so queries keep the pointer the
      // asset service gave them. The budget bounds the trigger overlap bitset: triggers x words of
      // uint64_t, which at the shipped caps is 64 x 4 x 8 = 2 KiB.
      if(state->objects.size()>size_t(config().max_objects))
        return fail_scene(error,doc,nullptr,"3D scene exceeds the configured object budget");
      for(size_t index=0;index<state->objects.size();++index) {
        auto &object=state->objects[index];
        if(object.has_collider) {
          state->colliders.push_back(uint32_t(index));
          object.collider_slot=uint32_t(state->colliders.size()-1);
          state->collider_volumes.emplace_back();
          state->collider_aabbs.resize((state->colliders.size())*6,NAN);
          // A stamp no pose can match, so the first refresh measures every collider exactly once.
          state->collider_poses.push_back(unmeasured_stamp());
          if(object.collider.shape==PhysicsShape3D::Convex&&*object.collider.convex_mesh) {
            const auto hull=state->cpu->assets->mesh3d(object.collider.convex_mesh);
            retain_unique(state->cpu->meshes,hull);
            object.convex_hull=hull.get();
            if(hull->vertices.size()>state->hull_points.size())
              state->hull_points.resize(hull->vertices.size());
          }
        }
        if(!object.has_trigger) continue;
        if(++trigger_count>max_triggers)
          return fail_scene(error,doc,&doc.objects()[object.document_index],"at most 64 TriggerVolume3D components are supported");
        object.trigger_slot=uint16_t(state->trigger_objects.size());
        state->trigger_objects.push_back(uint32_t(index));
      }
      // The camera rigs update() drives, and their targets resolved through the document the way
      // Parent3D's are, so a rig may name a character that appears later in the file.
      for(size_t index=0;index<state->objects.size();++index) {
        auto &object=state->objects[index];
        if(!object.has_rig_view) continue;
        state->camera_rigs.push_back(uint32_t(index));
        if(object.rig_target_document==scene_end) continue;
        if(object.rig_target_document>=state->document_objects.size()||
           state->document_objects[object.rig_target_document]==scene_end||
           !state->objects[state->document_objects[object.rig_target_document]].has_transform)
          return fail_scene(error,doc,&doc.objects()[object.document_index],
                            "CameraRig3D target needs a Transform3D entity in the same scene");
        object.rig_target_object=state->document_objects[object.rig_target_document];
      }
      if(!state->rigs.empty()) {
        state->ragdolls.resize(std::min<size_t>(config().max_ragdolls,state->rigs.size()));
        state->cpu->rig_bytes+=state->ragdolls.capacity()*sizeof(RagdollSlot3D);
      }
      if(state->any_effects()) {
        const auto &room=state->effects.room();
        ParticleLimits3D limits{uint16_t(state->particles.capacity()+room.particles)};
        limits.images=uint16_t(room.images);limits.meshes=uint16_t(room.meshes);limits.mesh_triangles=uint16_t(room.mesh_triangles);
        if(!session.ensure(resource_error) || !session.renderer->prepare_particles(limits,resource_error))
          return fail_scene(error,doc,nullptr,error_text(resource_error));
        state->renderer=session.renderer.get();
        state->shown_particles.particles.reserve(limits.particles);
        state->shown_particles.particle_images.reserve(limits.images);
        state->shown_particles.particle_meshes.reserve(limits.meshes);
        state->effect_lamps.reserve(room.lights);
        if(thread_detail::available && !state->particles.painter.prepare(limits))
          return fail_scene(error,doc,nullptr,error_text(Error3D::OutOfMemory));
        if(state->draws.size()+state->rope_draws.size()+state->billboards.size()+state->effects.pieces.size()>config().max_draws)
          return fail_scene(error,doc,nullptr,"The solid meshes of this scene's effects exceed its draw limit. Lower their amount or copies");
        if(!Impl::paint_effects(*state,resource_error)) return fail_scene(error,doc,nullptr,error_text(resource_error));
      }
      state->contact_words=(state->objects.size()+63)/64;
      state->trigger_contacts.assign(state->trigger_objects.size()*state->contact_words,0);
      // Steady state allocates nothing: the reserve covers a step reporting two overlap changes per
      // object, and a step that changes more grows the buffer once and keeps the capacity for the
      // rest of the scene's life.
      state->trigger_events.reserve(state->objects.size()*2);
      // Measure the level once here, so the first query of the first frame answers from finished
      // volumes rather than paying for a refresh mid-frame. The refresh stamps each volume's pose as
      // it measures it, which is what lets a later step skip the colliders that have not moved.
      state->collider_bounds_dirty=true;
      refresh_collider_bounds(*state);
      // The zone graph and its draw buckets are built here, once, so the first frame does not
      // allocate. links holds two entries per Portal3D and nothing else can grow it at run
      // time: adding or removing a component needs a reload.
      state->links.reserve(size_t(portals) * 2);
      state->lamps.reserve(state->objects.size());
      state->round_shadows.reserve(state->surroundings.round_shadows.size());
      if(!state->post_fx_objects.empty()) {
        state->post_fx.prepare(Renderer3D::render_width(),Renderer3D::render_height());
        // Effects are applied before the enlargement, also in a scene with nothing to render.
        if(Renderer3D::output_scale()>1 && !session.ensure_frame(resource_error))
          return fail_scene(error,doc,nullptr,error_text(resource_error));
      }
      if(state->surroundings.drawn()) {
        if(!session.ensure(resource_error) || !session.renderer->prepare_environment(resource_error))
          return fail_scene(error,doc,nullptr,error_text(resource_error));
        state->renderer=session.renderer.get();
      }
      if(thread_detail::available && !state->surroundings.weathers.empty()) state->screen_weather=std::make_unique<effects::PreparedWeather>();
      const auto &beams=state->surroundings.beams;
      if(!beams.empty()) {
        if(!session.ensure(resource_error)) return fail_scene(error,doc,nullptr,error_text(resource_error));
        state->renderer=session.renderer.get();
        auto &image=state->beam_image;
        image.width=image.source_width=effects::beam_image_width;
        image.height=image.source_height=effects::beam_image_height;
        image.pixels.assign(size_t(image.width)*image.height,UINT16_MAX);
        image.alpha.resize(image.pixels.size());
      }
      for(uint32_t index=0;index<beams.size();++index) {
        detail::SceneBillboard3D draw;draw.object=beams[index].object;draw.beam=index;
        const auto *source=&doc.objects()[state->objects[draw.object].document_index];
        if(state->billboards.size()+state->draws.size()>=config().max_draws) return fail_scene(error,doc,source,"3D scene exceeds its billboard draw budget");
        Impl::build_beam(*state,draw);
        const auto texture=session.billboard_texture(state->beam_image,{},{},resource_error);
        if(!texture) return fail_scene(error,doc,source,error_text(resource_error));
        state->textures.push_back(texture);draw.texture=texture->handle;
        draw.handle=state->renderer->create_billboard(draw.texture,resource_error);
        if(!draw.handle) return fail_scene(error,doc,source,error_text(resource_error));
        state->billboards.push_back(std::move(draw));
      }
      if(!audio_clips.empty()) state->audio.prepare(std::move(audio_clips));
      impl_->prepare_zones(*state);
      if(!prepare_physics(*state,doc,config(),error)) return false;
      for(const auto &object:state->objects) {
        Camera3DValue camera;Light3DValue light;
        if(object.has_camera && !world_camera(object,camera)) return fail_scene(error,doc,nullptr,"Parented Camera3D basis is not representable");
        if(object.has_light && !world_light(object,light)) return fail_scene(error,doc,nullptr,"Parented Light3D basis is not representable");
      }
      for(const auto &draw:state->billboards) {
        const auto &object=state->objects[draw.object];
        const auto placed=Impl::place_billboard(*state,draw,object.world,{});
        if(!state->renderer->set_billboard(draw.handle,placed.pose,placed.value,resource_error)) return fail_scene(error,doc,&doc.objects()[object.document_index],error_text(resource_error));
      }
      for(size_t index=0;index<state->objects.size();++index) {
        const auto &object=state->objects[index];
        if(!object.rope_handle) continue;
        if(!session.ensure(resource_error)) return fail_scene(error,doc,nullptr,error_text(resource_error));
        state->renderer=session.renderer.get();
        const auto rope_asset=rope_mesh_asset();retain_unique(state->cpu->meshes,rope_asset);
        const auto mesh=session.mesh(rope_asset,0,resource_error);
        if(!mesh) return fail_scene(error,doc,nullptr,error_text(resource_error));
        if(std::find(state->meshes.begin(),state->meshes.end(),mesh)==state->meshes.end()) state->meshes.push_back(mesh);
        for(uint16_t segment=0;segment<object.rope.segments;++segment) {
          if(state->draws.size()+state->rope_draws.size()+state->billboards.size()>=config().max_draws)
            return fail_scene(error,doc,nullptr,"Rope3D segments exceed the configured draw budget");
          const auto instance=state->renderer->create_instance(mesh->handle,{},resource_error);
          if(!instance) return fail_scene(error,doc,nullptr,error_text(resource_error));
          state->rope_draws.push_back({index,segment,instance,object.options_version});
          if(!state->renderer->set_material(instance,{},Color3D{uint8_t(object.rope.r),uint8_t(object.rope.g),uint8_t(object.rope.b)},resource_error) ||
             !state->renderer->set_cast_shadows(instance,object.rope.cast_shadows,resource_error) ||
             !state->renderer->set_render_options(instance,rope_render_options(object.rope),resource_error))
            return fail_scene(error,doc,nullptr,error_text(resource_error));
        }
      }
      if(require_camera && Impl::draws_anything(*state) && cameras!=1)
        return fail_scene(error,doc,nullptr,"3D geometry requires exactly one active Camera3D");
      // Draw the pose the scene starts in. Time 0 of a clip is a real pose, and a scene that is
      // never stepped - an editor preview, a paused menu - still has to show something, so the first
      // pose is applied here rather than waiting for the first update(). prepare already holds the
      // session mutex, which is exactly what rewriting renderer mesh storage needs.
      if(!state->rigs.empty()) impl_->write_rigs(*state, false);
      for(const auto &draw : state->draws) {
        const auto &object = state->objects[draw.object];
        if((draw.bone_pose || object.parent_object != scene_end) &&
           !state->renderer->set_affine_transform(draw.instance, draw.world_pose(object.world), resource_error))
          return fail_scene(error, doc, &doc.objects()[object.document_index], error_text(resource_error));
      }
      impl_->staged = std::move(state);
      impl_->error = error = {};
      return true;
    } catch(const ProjectAssetError &exception) {
      detail::scene_error(error, exception.path, 0, exception.what());
    } catch(const std::bad_alloc &) {
      fail_scene(error, doc, nullptr, "3D preparation ran out of memory; active scene retained");
    } catch(const std::exception &exception) {
      fail_scene(error, doc, nullptr, exception.what());
    }
    impl_->error = error;
    return false;
  }

  void Scene3D::finish(bool success, const SceneRuntime *runtime) noexcept {
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    if(success && impl_->staged) {
      impl_->staged->runtime = runtime;
      if(runtime) {
        for(auto &object : impl_->staged->objects) {
          object.entity = runtime->object_binding(object.document_index);
          if(const auto *parent=runtime->world().get<Parent3D>(object.entity)) object.parent_entity=parent->parent;
          impl_->staged->entities.push_back(object.entity);
        }
        std::sort(impl_->staged->entities.begin(), impl_->staged->entities.end(),
                  [](Entity a, Entity b) { return a.index() < b.index(); });
      }
      impl_->active.swap(impl_->staged);
      impl_->ragdoll_problem = nullptr;
      for(auto &emitter:impl_->active->particles.emitters)
        impl_->active->particles.start(emitter,impl_->active->objects[emitter.object].world,true);
      impl_->active->effects.start([&](uint32_t index) { return Impl::live_pose(*impl_->active,index); });
      if(runtime && !impl_->active->audio_objects.empty()) {
        auto &state=*impl_->active;
        impl_->sync_audio(state);
        for(const auto index:state.audio_objects) {
          const auto &object=state.objects[index];
          if(object.emitter.play_on_start) state.audio.play(object.audio_voice);
        }
        state.audio.activate();
      }
      ++impl_->session->epoch;
      impl_->statistics.refresh_required = false;
      reset_clock(impl_->clock);
    }
    impl_->staged.reset();
  }

  bool Scene3D::preview_transform(uint32_t document_index, const Transform3DValue &value, Error3D &error) noexcept {
    error=Error3D::None;
    if(!impl_->active || impl_->active->runtime) {error=Error3D::InvalidHandle;return false;}
    Transform3D transform{value.position.x,value.position.y,value.position.z,value.rotation_x,value.rotation_y,value.rotation_z,value.rotation_w,
                          value.scale.x,value.scale.y,value.scale.z};
    if(validate_transform3d(transform)) {error=Error3D::InvalidTransform;return false;}
    normalize_quaternion3d(transform.rotation_x,transform.rotation_y,transform.rotation_z,transform.rotation_w);
    auto &state=*impl_->active;
    for(auto &object:state.objects) {
      if(object.document_index!=document_index || !object.has_transform || !object.alive) continue;
      const auto before=object.transform;object.transform=transform;state.pose_changed(object);
      if(!hierarchy_values(state)) {
        object.transform=before;hierarchy_values(state);
        error=Error3D::InvalidTransform;return false;
      }
      return true;
    }
    error=Error3D::InvalidHandle;return false;
  }

  bool Scene3D::preview_rig(uint32_t document_index, PreviewRig3D &output) noexcept {
    auto *state=impl_->active.get();
    if(!state || state->runtime || document_index>=state->document_objects.size()) return false;
    const auto index=state->document_objects[document_index];
    if(index==scene_end) return false;
    auto &object=state->objects[index];
    if(!object.alive || !object.rig || object.rig->broken) return false;
    auto &rig=*object.rig;
    output={&rig.player,rig.bones.data(),rig.bones.size(),rig.skeleton.get(),rig.animations.get(),&object.animator};
    return true;
  }

  bool Scene3D::world_transform(uint32_t document_index,Affine3D &output) const noexcept {
    auto *state=impl_->staged?impl_->staged.get():impl_->active.get();
    if(!state || document_index>=state->document_objects.size()) return false;
    const auto index=state->document_objects[document_index];
    Error3D error;
    if(index==scene_end || !impl_->render_values(*state,error)) return false;
    const auto &object=state->objects[index];
    if(!object.alive || !object.has_transform) return false;
    output=object.render_world;return true;
  }

  bool Scene3D::parent_transform(uint32_t document_index,Affine3D &output) const noexcept {
    auto *state=impl_->staged?impl_->staged.get():impl_->active.get();
    if(!state || document_index>=state->document_objects.size()) return false;
    const auto index=state->document_objects[document_index];
    Error3D error;
    if(index==scene_end || !impl_->render_values(*state,error)) return false;
    const auto &object=state->objects[index];
    if(!object.alive || !object.has_transform) return false;
    output=object.parent_object==scene_end?Affine3D{}:state->objects[object.parent_object].render_world;return true;
  }

  Physics3D *Scene3D::physics() noexcept {return impl_->active?impl_->active->physics.get():nullptr;}
  PhysicsBody3D Scene3D::physics_body(Entity entity) const noexcept {
    if(!impl_->active || !entity || (impl_->active->runtime && !impl_->active->runtime->world().alive(entity))) return {};
    for(const auto &object:impl_->active->objects)
      if(object.entity.index()==entity.index() && object.entity.generation()==entity.generation() && object.alive) return object.body_handle;
    return {};
  }
  bool Scene3D::zone_visible(Entity zone) const noexcept {
    auto *state=impl_->active.get();
    if(!state || !zone || state->zone_count==0) return true;
    if(state->runtime && !state->runtime->world().alive(zone)) return true;
    for(uint16_t slot=0;slot<state->zone_count;++slot) {
      const auto &object=state->objects[state->zone_object[slot]];
      if(object.entity.index()==zone.index() && object.entity.generation()==zone.generation())
        return (state->visible_zones & (1ull<<slot)) != 0;
    }
    // Not a zone entity: nothing to decline, so a caller asking about it gets the answer
    // that keeps its own behaviour unchanged.
    return true;
  }
  bool Scene3D::play_audio(Entity entity) noexcept {
    if(!impl_->active || !impl_->active->runtime || !impl_->active->runtime->world().alive(entity)) return false;
    auto &state=*impl_->active;
    for(const auto index:state.audio_objects) {
      const auto &object=state.objects[index];
      if(object.entity.index()==entity.index() && object.entity.generation()==entity.generation()) {
        state.audio.play(object.audio_voice);
        return true;
      }
    }
    return false;
  }
  bool Scene3D::stop_audio(Entity entity) noexcept {
    if(!impl_->active || !impl_->active->runtime || !impl_->active->runtime->world().alive(entity)) return false;
    auto &state=*impl_->active;
    for(const auto index:state.audio_objects) {
      const auto &object=state.objects[index];
      if(object.entity.index()==entity.index() && object.entity.generation()==entity.generation()) {
        state.audio.stop(object.audio_voice);
        return true;
      }
    }
    return false;
  }
  size_t Scene3D::zone_debug(const Camera3DValue *camera, ZoneDebug3D *output, size_t capacity) const noexcept {
    auto *state = impl_->staged ? impl_->staged.get() : impl_->active.get();
    if(!state || !output || capacity == 0 || state->zone_count == 0) return 0;
    Error3D error;
    if(!impl_->render_values(*state, error)) return 0;
    // A supplied camera is asked the same question the frame's camera is asked, so the overlay
    // shows the pass's real answer for the view it is drawn into rather than a guess. Passing
    // null reads the last frame's cached decision and leaves it alone.
    const uint64_t mask = camera ? impl_->visible_zone_mask(*state, *camera) : state->visible_zones;
    size_t written = 0;
    for(uint16_t slot = 0; slot < state->zone_count && written < capacity; ++slot) {
      const auto &zone = state->objects[state->zone_object[slot]];
      if(!zone.has_visibility_zone || validate_zone3d(zone.visibility_zone)) continue;
      float low[3], high[3];
      impl_->zone_bounds(zone, zone.world, low, high);
      output[written++] = {true, zone.document_index, {low[0], low[1], low[2]},
                           {high[0], high[1], high[2]}, (mask & (1ull << slot)) != 0};
    }
    for(const auto &object : state->objects) {
      if(written >= capacity) break;
      if(!object.has_portal || !object.alive) continue;
      float low[3], high[3];
      impl_->portal_bounds(object, object.render_world, low, high);
      output[written++] = {false, object.document_index, {low[0], low[1], low[2]},
                           {high[0], high[1], high[2]}, object.portal.open};
    }
    return written;
  }
  bool Scene3D::billboard_corners(uint32_t document_index,SceneBillboardKind3D kind,const Camera3DValue &camera,Vec3D *output) const noexcept {
    auto *state=impl_->staged?impl_->staged.get():impl_->active.get();Error3D error;
    if(!state || document_index>=state->document_objects.size() || !impl_->render_values(*state,error)) return false;
    const auto index=state->document_objects[document_index];if(index==scene_end) return false;
    const auto &object=state->objects[index];if(!object.alive) return false;
    if(kind==SceneBillboardKind3D::Water) {
      for(const auto &part:state->surroundings.waters) if(part.object==index) {
        const auto sheet=Impl::water_sheet(part.value,object.render_world);
        const float cosine=std::cos(sheet.yaw),sine=std::sin(sheet.yaw);
        for(unsigned corner=0;corner<4;++corner) {
          const float x=(corner==1||corner==2?.5f:-.5f)*sheet.size_x,z=(corner<2?.5f:-.5f)*sheet.size_z;
          output[corner]={sheet.position.x+x*cosine+z*sine,sheet.position.y,sheet.position.z-x*sine+z*cosine};
        }
        return true;
      }
      return false;
    }
    auto draw_index=kind==SceneBillboardKind3D::Ui?object.ui_draw:kind==SceneBillboardKind3D::Decal?object.decal_draw:object.sprite_draw;
    if(kind==SceneBillboardKind3D::Beam) {
      draw_index=scene_end;
      for(size_t slot=0;slot<state->billboards.size();++slot) {
        const auto &draw=state->billboards[slot];
        if(draw.beam!=draw.no_beam && draw.object==index) draw_index=uint32_t(slot);
      }
    }
    if(draw_index==scene_end) return false;
    const auto placed=Impl::place_billboard(*state,state->billboards[draw_index],object.render_world,billboard_eye(camera));
    return billboard_corners3d(placed.pose,placed.value,camera,output);
  }

  bool Scene3D::active_camera(Camera3DValue &output) const noexcept {
    auto *state=impl_->active.get();
    Error3D error;
    return state && impl_->render_values(*state,error) && impl_->screen_camera(*state,output);
  }
  bool Scene3D::world_to_screen(Vec3D world_point,ProjectPoint3D &output) const noexcept {
    Camera3DValue camera;
    if(!active_camera(camera)) return false;
    return project_point3d(world_point,camera,Renderer3D::screen_width(),Renderer3D::screen_height(),output);
  }
  bool Scene3D::sphere_cast_3d(Vec3D origin,Vec3D direction,float max_distance,float radius,uint32_t mask,
                               SceneQueryHit3D &hit,Entity ignore) const noexcept {
    auto *state=impl_->active.get();
    if(!state||!(max_distance>=0)||!(radius>=0)||mask==0) return false;
    Error3D error;
    if(!impl_->query_ready(*state,error)) return false;
    LevelQuery3D query{*state,mask};
    if(ignore) for(size_t index=0;index<state->objects.size();++index)
      if(same_entity(state->objects[index].entity,ignore)) {query.ignore=index;break;}
    ShapeContact3D contact;
    if(!query(origin,direction,max_distance,radius,contact)) return false;
    const auto &object=state->objects[query.hit_object];
    hit={object.entity,object.document_index,contact.distance,contact.point,contact.normal,
         object.collider.category};
    return true;
  }
  bool Scene3D::raycast_3d(Vec3D origin,Vec3D direction,float max_distance,uint32_t mask,
                           SceneQueryHit3D &hit,Entity ignore) const noexcept {
    // A hitscan is a sphere cast of radius 0: one entry point answers a ray, a swept sphere and a
    // ground probe, because a swept sphere is a ray against the collider grown by that radius.
    return sphere_cast_3d(origin,direction,max_distance,0,mask,hit,ignore);
  }
  bool Scene3D::sphere_cast_3d(Entity caster,Vec3D origin,Vec3D direction,float max_distance,float radius,
                               SceneQueryHit3D &hit) const noexcept {
    auto *state=impl_->active.get();
    Error3D error;
    // Reads the live component first, so that a mask written this frame already counts.
    if(!state||!caster||!impl_->query_ready(*state,error)) return false;
    for(const auto index:state->colliders) if(const auto &object=state->objects[index];object.alive&&same_entity(object.entity,caster))
      return sphere_cast_3d(origin,direction,max_distance,radius,object.collider.mask,hit,caster);
    return false;
  }
  bool Scene3D::raycast_3d(Entity caster,Vec3D origin,Vec3D direction,float max_distance,SceneQueryHit3D &hit) const noexcept {
    return sphere_cast_3d(caster,origin,direction,max_distance,0,hit);
  }
  bool Scene3D::move_and_slide(Entity entity,const CharacterMove3D &move,float seconds,
                               CharacterStep3D &output) noexcept {
    auto *state=impl_->active.get();
    if(!state||!entity) return false;
    Error3D error;
    if(!impl_->query_ready(*state,error)) return false;
    if(state->runtime&&!state->runtime->world().alive(entity)) return false;
    Object3D *object=nullptr;
    size_t object_index=SIZE_MAX;
    for(size_t index=0;index<state->objects.size();++index) {
      if(!same_entity(state->objects[index].entity,entity)) continue;
      if(!state->objects[index].alive) return false;
      object=&state->objects[index];object_index=index;break;
    }
    if(!object||!object->has_controller||!object->has_transform) return false;
    const auto &controller=object->controller;
    CapsuleRules3D rules;
    rules.radius=controller.radius;
    rules.height=controller.height;
    rules.step_height=controller.step_height;
    // One cosine per call rather than per contact: an author thinks in degrees, and the capsule
    // maths wants a compare it can do cheaply.
    rules.max_slope_cos=float(std::cos(double(controller.max_slope_deg)*3.14159265358979323846/180.0));
    // The entity origin is the capsule base, the convention CharacterController3D documents: the
    // Transform3D position is where the character stands, not the middle of its capsule.
    const Vec3D feet{object->transform.x,object->transform.y,object->transform.z};
    // The scene owns the fall so a game need not carry vertical speed between frames: jump_speed
    // starts it, gravity drives it, landing ends it. apply_gravity=false hands the vertical speed to
    // the caller instead, which is what a game with its own fall rules - or a hover - needs.
    float vertical=move.apply_gravity
      ?(move.jump_speed>0?move.jump_speed:object->fall_speed)-controller.gravity*seconds
      :move.velocity.y;
    LevelQuery3D query{*state,controller.collision_mask};
    query.ignore=object_index;
    CapsuleStep3D step;
    if(!move_capsule3d(rules,feet,{move.velocity.x,vertical,move.velocity.z},seconds,query,step)) return false;
    // Snap: a character that walked off a lip one step_height tall stays on the level instead of
    // starting a fall it never asked for. Probed only when the walk ended off the floor, and only
    // straight down, which is what a step-height lip needs and nothing more.
    if(controller.snap_to_ground&&!step.grounded&&rules.step_height>0) {
      ShapeContact3D below;
      if(query(Vec3D{step.feet.x,step.feet.y+rules.radius,step.feet.z},Vec3D{0,-1,0},
               rules.step_height,rules.radius,below)&&below.normal.y>=rules.max_slope_cos) {
        step.feet.y-=below.distance;
        step.risen-=below.distance;
        step.grounded=true;
        step.ground_normal=below.normal;
      }
    }
    output={step.feet,{step.travelled.x/seconds,step.risen/seconds,step.travelled.z/seconds},
            step.ground_normal,step.grounded,step.stepped_up,step.blocked_by};
    // The fall carries across frames, so a game only ever says "walk this way, jump now": landing
    // ends the fall, and a jump outranks the current fall speed for the step it is issued on.
    object->fall_speed=step.grounded?0:vertical;
    Transform3D next=object->transform;
    next.x=step.feet.x;next.y=step.feet.y;next.z=step.feet.z;
    if(const char *reason=validate_transform3d(next)) {detail::scene_error(impl_->error,{},0,reason);return false;}
    // Writing the live Transform3D is what Motion3D does (update() writes it and re-polls), so the
    // next render() draws the character where the move ended it and any parent follows it.
    if(state->runtime) {
      if(auto *live=state->runtime->world().get<Transform3D>(entity)) *live=next;
    }
    object->transform=next;
    state->pose_changed(*object);
    // The mover may carry a Collider3D that other queries and triggers test, so the measured volumes
    // are stale the moment it moves.
    state->collider_bounds_dirty=true;
    return true;
  }
  bool Scene3D::start_ragdoll(Entity entity,const Ragdoll3DHit &hit) noexcept {
    return impl_->start_ragdoll(entity,Ragdoll3DSettings{hit},true);
  }
  bool Scene3D::start_ragdoll(Entity entity,const Ragdoll3DSettings &settings) noexcept {
    return impl_->start_ragdoll(entity,settings,false);
  }
  bool Scene3D::stop_ragdoll(Entity entity) noexcept {
    auto *state=impl_->active.get();
    auto *rig=state&&entity?Impl::find_rig(*state,entity):nullptr;
    if(!rig) return false;
    Impl::write_limp(*state,rig->object,false);
    if(!rig->ragdoll) return false;
    Impl::take_back(*rig);
    return true;
  }
  bool Scene3D::animation_state(Entity entity,AnimationState3D &output) const noexcept {
    const auto *state=impl_->active.get();
    const auto *rig=state&&entity?Impl::find_rig(*state,entity):nullptr;
    if(!rig) return false;
    output.body=rig->player.state(AnimationPart3D::Body);
    output.upper=rig->player.state(AnimationPart3D::UpperBody);
    return true;
  }
  bool Scene3D::restart_animation(Entity entity,AnimationPart3D part) noexcept {
    auto *state=impl_->active.get();
    Error3D ignored;
    // A clip named just now has to start before it can start again.
    if(!state||!entity||!impl_->query_ready(*state,ignored)) return false;
    auto *rig=Impl::find_rig(*state,entity);
    if(!rig) return false;
    const auto &animator=state->objects[rig->object].animator;
    const bool upper=part==AnimationPart3D::UpperBody;
    const auto *clip=find_clip3d(*rig->animations,upper?animator.upper_clip:animator.clip);
    return clip&&rig->player.play(part,clip,{upper?animator.upper_speed:animator.speed,upper?animator.upper_loop:animator.loop,
                                             rig->ragdoll?0:animator.fade_seconds});
  }
  RagdollState3D Scene3D::ragdoll_state(Entity entity) const noexcept {
    const auto *state=impl_->active.get();
    const auto *rig=state&&entity?Impl::find_rig(*state,entity):nullptr;
    if(!rig||!rig->ragdoll) return RagdollState3D::None;
    return rig->ragdoll->body.resting()?RagdollState3D::Resting:RagdollState3D::Moving;
  }
  const char *Scene3D::ragdoll_problem() const noexcept { return impl_->ragdoll_problem; }
  bool Scene3D::burst_particles(Entity entity) noexcept {
    auto *state=impl_->active.get();
    Error3D ignored;
    if(!state || !entity || state->particles.empty() || !impl_->runtime_values(*state,ignored)) return false;
    for(auto &emitter:state->particles.emitters) {
      const auto &object=state->objects[emitter.object];
      if(!object.alive || !same_entity(object.entity,entity)) continue;
      emitter.effect.set_pose(object.world);
      emitter.effect.burst();
      return true;
    }
    return false;
  }
  bool Scene3D::preview_particles(uint32_t elapsed_ms) noexcept {
    auto *state=impl_->active.get();
    if(!state || state->runtime || !state->any_effects()) return false;
    Impl::step_particles(*state,elapsed_ms);
    state->particles.replay(elapsed_ms);
    state->effects.replay(elapsed_ms,[state](uint32_t index) { return Impl::live_pose(*state,index); });
    return true;
  }
  bool Scene3D::preview_effect(uint32_t document_index, uint32_t time_ms) noexcept {
    auto *state=impl_->active.get();
    if(!state || state->runtime) return false;
    for(auto &source:state->effects.sources) {
      const auto &object=state->objects[source.object];
      if(object.document_index!=document_index || !source.asset) continue;
      state->effects.seek(source,time_ms,object.world);
      return true;
    }
    return false;
  }
  EffectPlay3D Scene3D::play_effect(Entity effect) noexcept { return play_effect_on(effect,effect); }
  EffectPlay3D Scene3D::play_effect_on(Entity effect, Entity target) noexcept {
    return impl_->play_effect(effect,[&](Prepared3D &state,auto &source) -> uint32_t {
      for(size_t index=0;index<state.objects.size();++index) {
        const auto &object=state.objects[index];
        if(object.alive && object.has_transform && same_entity(object.entity,target)) return state.effects.play(source,uint32_t(index),object.world,false);
      }
      return 0;
    });
  }
  EffectPlay3D Scene3D::play_effect_at(Entity effect, Vec3D position, Vec3D up) noexcept {
    if(!vec3d_finite(position) || !vec3d_normalize(up)) return {};
    Vec3D right=vec3d_cross(up,std::fabs(up.z)<.9f?Vec3D{0,0,1}:Vec3D{1,0,0});
    vec3d_normalize(right);
    const Vec3D back=vec3d_cross(right,up);
    Affine3D pose;
    pose.m={right.x,up.x,back.x,position.x,right.y,up.y,back.y,position.y,right.z,up.z,back.z,position.z};
    return impl_->play_effect(effect,[&](Prepared3D &state,auto &source) { return state.effects.play(source,source.object,pose,true); });
  }
  bool Scene3D::stop_effect(EffectPlay3D play, bool at_once) noexcept { return impl_->active && impl_->active->effects.stop(play.id,at_once); }
  bool Scene3D::effect_playing(EffectPlay3D play) const noexcept { return impl_->active && impl_->active->effects.playing(play.id); }
  std::vector<std::string> Scene3D::effect_audio() const {
    std::vector<std::string> result;
    if(impl_->staged) for(const auto &source:impl_->staged->effects.sources)
      if(source.asset && !source.asset->cues.empty() && std::find(result.begin(),result.end(),source.asset->file.audio)==result.end())
        result.push_back(source.asset->file.audio);
    return result;
  }
  void Scene3D::take_effect_sounds(void *context, void (*play)(void *, const std::string &, const std::string &)) noexcept {
    if(!impl_->active) return;
    auto &effects=impl_->active->effects;
    for(size_t i=0;i<effects.sound_count;++i) play(context,*effects.sounds[i].audio,*effects.sounds[i].cue);
    effects.sound_count=0;
  }
  ParticleList3D Scene3D::frame_particles() const noexcept {
    return impl_->active?impl_->active->shown_particles.particle_list():ParticleList3D{};
  }
  void Scene3D::present_particles(const ParticleList3D &particles, const Camera3DValue &camera, const ParticlePicture3D &picture) noexcept {
    if(impl_->active) impl_->active->particles.painter.draw(picture,camera,particles);
  }
  void Scene3D::present_held_particles(const ParticlePicture3D &picture) noexcept {
    if(impl_->active) impl_->active->particles.painter.draw_held(picture);
  }
  const std::vector<TriggerEvent3D> &Scene3D::trigger_events() const noexcept {
    static const std::vector<TriggerEvent3D> none;
    return impl_->active?impl_->active->trigger_events:none;
  }
  bool Scene3D::pick(const Camera3DValue &camera,float x,float y,uint16_t width,uint16_t height,
                     ScenePick3D &output,Error3D &error) const noexcept {
    return pick_surface(camera,x,y,width,height,true,output,error);
  }
  bool Scene3D::pick_surface(const Camera3DValue &camera,float x,float y,uint16_t width,uint16_t height,bool beams,
                             ScenePick3D &output,Error3D &error) const noexcept {
    error=Error3D::None;Vec3D origin,direction,forward,right,up;
    if(!camera_ray3d(camera,x,y,width,height,origin,direction) || !camera_basis3d(camera,forward,right,up)) {
      error=Error3D::InvalidCamera;return false;
    }
    auto *state=impl_->active.get();
    if(!state || !impl_->render_values(*state,error)) return false;
    const double ray_depth=vec3d_dot(direction,forward);
    if(ray_depth<=0) return false;
    const double near_distance=camera.near_plane/ray_depth,far_distance=camera.far_plane/ray_depth;
    float nearest=std::numeric_limits<float>::max();ScenePick3D hit;bool found=false;
    const auto accept=[&](float distance,const Object3D &object,float u,float v,bool ui) {
      if(distance<near_distance || distance>far_distance || distance>=nearest) return;
      nearest=distance;found=true;hit={object.entity,object.document_index,distance,
        {origin.x+direction.x*distance,origin.y+direction.y*distance,origin.z+direction.z*distance},u,v,ui};
    };
    const auto mesh_hit=[&](const MeshAsset3D &asset,const Affine3D &world,const Object3D &object) {
      Affine3D inverse;if(!affine3d_inverse(world,inverse)) return;
      const auto local_origin=affine3d_point(inverse,origin),local_direction=affine3d_vector(inverse,direction);
      for(const auto &primitive:asset.primitives) for(size_t i=0;i<primitive.indices.size();i+=3) {
        float distance,u,v;
        const auto a=asset.vertices[primitive.indices[i]].position;
        const auto b=asset.vertices[primitive.indices[i+1]].position;
        const auto c=asset.vertices[primitive.indices[i+2]].position;
        if(!object.mesh.double_sided && vec3d_dot(vec3d_cross(vec3d_subtract(b,a),vec3d_subtract(c,a)),local_direction)>=0) continue;
        if(ray_triangle3d(local_origin,local_direction,a,b,c,distance,u,v))
          accept(distance,object,u,v,false);
      }
    };
    // Picking tests the mesh that is actually drawn, so a distant entity is hit where its
    // cheaper level has geometry rather than where the nearest one did. The level comes from
    // the camera this pick casts from, which need not be the one that drew the last frame.
    const Vec3D beam_eye = billboard_eye(camera);
    for(const auto &object:state->objects) {
      if(!object.alive || !object.has_mesh || !object.mesh.visible || !object.mesh_asset) continue;
      if(const auto *asset=object.mesh_levels[lod_level_for(object,camera)]) mesh_hit(*asset,object.render_world,object);
    }
    for(const auto &draw:state->billboards) {
      const auto &object=state->objects[draw.object];if(!object.alive) continue;
      const bool beam=draw.beam!=draw.no_beam;
      if(beam && !beams) continue;
      const auto placed=Impl::place_billboard(*state,draw,object.render_world,beam_eye);
      const auto &value=placed.value;
      if(!placed.shown() || value.clip_bottom == 1) continue;
      Vec3D corners[4];if(!billboard_corners3d(placed.pose,value,camera,corners)) {error=Error3D::InvalidTransform;return false;}
      for(unsigned triangle=0;triangle<2;++triangle) {
        float distance,u,v;
        if(!ray_triangle3d(origin,direction,corners[0],corners[triangle?2:1],corners[triangle?3:2],distance,u,v)) continue;
        const float tx=triangle?u:u+v,ty=triangle?1-u-v:1-v;
        if(beam) {
          // A beam's faint edge is not something to click on.
          constexpr float clickable=12;
          const auto &source=state->surroundings.beams[draw.beam].value;
          if(effects::beam_row(source.start_width,source.end_width,ty).at(tx*2-1)*float(value.opacity)>=clickable)
            accept(distance,object,tx,ty,false);
          continue;
        }
        const auto &texture=detail::billboard_pixels(draw);
        const float source_u=value.flip_x?1-tx:tx;
        const float source_v=ty*(1-value.clip_bottom);
        const auto px=value.source_x+std::min<unsigned>(value.source_width-1,unsigned(std::max(0.f,source_u)*value.source_width));
        const auto py=value.source_y+std::min<unsigned>(value.source_height-1,unsigned(std::max(0.f,source_v)*value.source_height));
        const unsigned alpha=(unsigned(texture.alpha[size_t(py)*texture.width+px])*value.opacity+127)/255;
        if(!alpha || (value.blend==BillboardBlend3D::Cutout && alpha<value.alpha_cutoff)) continue;
        accept(distance,object,tx,source_v,bool(draw.panel));
      }
    }
    for(const auto &part:state->surroundings.waters) {
      const auto &object=state->objects[part.object];
      // Water is only drawn from above.
      if(!object.alive || !part.value.visible || direction.y>=0) continue;
      const auto sheet=Impl::water_sheet(part.value,object.render_world);
      const float distance=(sheet.position.y-origin.y)/direction.y;
      if(!(distance>0)) continue;
      const float dx=origin.x+direction.x*distance-sheet.position.x,dz=origin.z+direction.z*distance-sheet.position.z;
      const float cosine=std::cos(sheet.yaw),sine=std::sin(sheet.yaw);
      const float across=(dx*cosine-dz*sine)/sheet.size_x,along=(dx*sine+dz*cosine)/sheet.size_z;
      if(sheet.round?across*across+along*along<=.25f:std::fabs(across)<=.5f&&std::fabs(along)<=.5f)
        accept(distance,object,across+.5f,along+.5f,false);
    }
    // Rope segments are opaque meshes too; they must not permit clicks through them.
    for(const auto &draw:state->rope_draws) {
      const auto &object=state->objects[draw.object];if(!object.alive || !object.rope.enabled) continue;
      PhysicsRopeNode3D a,b;PhysicsError3D failure;
      if(!state->physics->rope_node(object.rope_handle,draw.segment,a,failure) ||
         !state->physics->rope_node(object.rope_handle,draw.segment+1,b,failure)) {error=Error3D::InvalidHandle;return false;}
      Vec3D axis=vec3d_subtract(b.position,a.position);const float length=std::hypot(axis.x,axis.y,axis.z);
      if(length<=.000001f) continue;
      const Vec3D y_axis{axis.x/length,axis.y/length,axis.z/length};
      Vec3D x_axis=vec3d_cross(std::fabs(y_axis.y)<.9f?Vec3D{0,1,0}:Vec3D{1,0,0},y_axis);
      vec3d_normalize(x_axis);const auto z_axis=vec3d_cross(x_axis,y_axis);const float radius=object.rope.radius;
      const Affine3D transform{{x_axis.x*radius,axis.x,z_axis.x*radius,a.position.x,
        x_axis.y*radius,axis.y,z_axis.y*radius,a.position.y,x_axis.z*radius,axis.z,z_axis.z*radius,a.position.z}};
      mesh_hit(*rope_mesh_asset(),transform,object);
    }
    if(found) output=hit;
    return found;
  }

  Ui3DAction Scene3D::pointer(const Camera3DValue &camera,float x,float y,uint16_t width,uint16_t height,bool down,Error3D &error) {
    error=Error3D::None;if(!impl_->active) return {};
    auto &state=*impl_->active;if(!impl_->render_values(state,error)) return {};
    ScenePick3D hit;bool picked=false;
    if(x>=0 && y>=0 && x<width && y<height) {
      // A panel stays usable behind a beam of light.
      picked=pick_surface(camera,x,y,width,height,false,hit,error);if(error!=Error3D::None) return {};
    }
    uint32_t hovered=scene_end;
    if(picked && hit.ui && hit.document_index<state.document_objects.size()) {
      const auto object_index=state.document_objects[hit.document_index];
      if(object_index!=scene_end && state.objects[object_index].ui.interactive) hovered=state.objects[object_index].ui_draw;
    }
    if(down && !state.pointer_down) state.pointer_capture=hovered;
    Ui3DAction action;
    const auto apply=[&](uint32_t index,bool pressed,bool inside) {
      auto &draw=state.billboards[index];const auto &object=state.objects[draw.object];
      const int px=inside?std::min<int>(draw.panel->width()-1,int(hit.u*draw.panel->width())):-1;
      const int py=inside?std::min<int>(draw.panel->height()-1,int(hit.v*draw.panel->height())):-1;
      const auto result=draw.panel->pointer(px,py,pressed);draw.texture_dirty|=result.changed;
      action={object.entity,object.document_index,result.activated,result.captured};
    };
    if(state.pointer_capture!=scene_end) {
      const auto index=state.pointer_capture;const auto &object=state.objects[state.billboards[index].object];
      const bool enabled=object.alive && object.ui.visible && object.ui.interactive;
      apply(index,down && enabled,enabled && hovered==index);
      action.captured=true;
      if(!down || !enabled) state.pointer_capture=scene_end;
    } else if(hovered!=scene_end) apply(hovered,false,true);
    if(state.pointer_hover!=scene_end && state.pointer_hover!=hovered && state.pointer_hover!=state.pointer_capture) {
      auto &draw=state.billboards[state.pointer_hover];const auto result=draw.panel->pointer(-1,-1,false);draw.texture_dirty|=result.changed;
    }
    state.pointer_hover=hovered;state.pointer_down=down;return action;
  }

  Ui3DAction Scene3D::pointer(float x,float y,bool down,Error3D &error) {
    error=Error3D::None;if(!impl_->active) return {};
    auto &state=*impl_->active;if(!impl_->render_values(state,error)) return {};
    bool have_ui=false;for(const auto &draw:state.billboards) have_ui|=bool(draw.panel);
    if(!have_ui) return {};
    Camera3DValue camera;bool found=false;
    for(const auto &object:state.objects) if(object.alive && object.has_camera && object.camera.active) {
      if(found || !world_camera(object,camera,true)) {error=Error3D::InvalidCamera;return {};}
      found=true;
    }
    if(!found) {error=Error3D::InvalidCamera;return {};}
    return pointer(camera,x,y,Renderer3D::screen_width(),Renderer3D::screen_height(),down,error);
  }

  Ui3DAction Scene3D::navigate_ui(Entity entity,int dx,int dy,bool accept,Error3D &error) {
    error=Error3D::None;if(!impl_->active || !entity) {error=Error3D::InvalidHandle;return {};}
    auto &state=*impl_->active;if(!impl_->runtime_values(state,error)) return {};
    if(state.runtime && !state.runtime->world().alive(entity)) {error=Error3D::InvalidHandle;return {};}
    for(auto &object:state.objects) if(object.entity.index()==entity.index() && object.entity.generation()==entity.generation() && object.alive) {
      if(object.ui_draw==scene_end) {error=Error3D::InvalidHandle;return {};}
      if(!object.ui.visible || !object.ui.interactive) return {};
      auto &draw=state.billboards[object.ui_draw];const auto result=draw.panel->navigate(dx,dy,accept);draw.texture_dirty|=result.changed;
      return {object.entity,object.document_index,result.activated,result.captured};
    }
    error=Error3D::InvalidHandle;return {};
  }

  bool Scene3D::render(blit::Surface &surface, Error3D &error, const Camera3DValue *navigation_camera) {
    return render_frame(surface,error,navigation_camera,nullptr,!navigation_camera);
  }

  bool Scene3D::render_frame(blit::Surface &surface, Error3D &error, const Camera3DValue *navigation_camera, detail::ScreenLayers3D *raw,
                             bool held) {
    error = Error3D::None;
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    // A guard-band build renders a frame larger than the screen and a screen-sized target gets its
    // centre, drawn at the same pixel scale. An output scale enlarges that centre to the screen.
    const auto &session = *impl_->session;
    const bool enlarge = Renderer3D::output_scale() > 1;
    const bool separate = session.frame && surface.bounds.w == Renderer3D::screen_width() && surface.bounds.h == Renderer3D::screen_height();
    if(separate && (!surface.data || surface.format != blit::PixelFormat::RGB565 || surface.pixel_stride != 2 ||
                    surface.row_stride < size_t(surface.bounds.w) * 2 ||
                    (enlarge && ((reinterpret_cast<uintptr_t>(surface.data) | surface.row_stride) & 1)))) {
      error = Error3D::InvalidSurface;
      return false;
    }
    blit::Surface &target = separate ? *session.frame_surface : surface;
    const auto finish_frame=[&](const detail::ScreenLayers3D &layers) {
      if(raw) { *raw=layers;return true; }
      // This frame is drawn and the session is locked, so the second core is free. The other frame modes
      // may be drawing the next frame while they present, and keep their effects on one thread.
      auto *const lanes=Renderer3D::lanes()>1?session.renderer.get():nullptr;
      if(separate && enlarge) return present_view(*session.view_surface,surface,layers,error,lanes);
      if(separate) Impl::crop(*session.view_surface,surface);
      return present_layers(surface,layers,error,lanes);
    };
    if(!has_geometry()) {
      if(impl_->active && !impl_->active->post_fx_objects.empty() && !impl_->runtime_values(*impl_->active,error)) return false;
      detail::ScreenLayers3D layers;
      if(impl_->active) layers.fx=Impl::screen_effects(*impl_->active);
      if(impl_->session->renderer) {
        if(!Impl::clear_view(*impl_->session->renderer,target,error)) return false;
        return finish_frame(layers);
      }
      if(!surface.data || surface.format != blit::PixelFormat::RGB565 || surface.pixel_stride != 2 ||
         ((surface.bounds.w != Renderer3D::render_width() || surface.bounds.h != Renderer3D::render_height()) &&
          (surface.bounds.w != Renderer3D::screen_width() || surface.bounds.h != Renderer3D::screen_height())) ||
         surface.row_stride < size_t(surface.bounds.w) * 2 || (reinterpret_cast<uintptr_t>(surface.data) & 1) || (surface.row_stride & 1)) {
        error = Error3D::InvalidSurface;
        return false;
      }
      const auto pen = target.pen;
      const auto clip = target.clip;
      target.clip = blit::Rect(0, 0, target.bounds.w, target.bounds.h);
      target.pen = blit::Pen(config().renderer.clear_color.r, config().renderer.clear_color.g,
                             config().renderer.clear_color.b);
      target.clear();
      target.pen = pen;
      target.clip = clip;
      return finish_frame(layers);
    }
    auto &state = *impl_->active;
    Impl::show_held(state, held);
    Impl::FrameValues frame;
    if(!impl_->frame_values(state, navigation_camera, frame, error)) return false;
    // A guard-band render widens the camera after the pass ran, so rooms and lights are chosen
    // again for the camera that is actually drawn with. Once per frame, no allocation.
    if(separate && session.view_surface->bounds != session.frame_surface->bounds) {
      frame.camera = guard_band_camera3d(frame.camera, session.view_surface->bounds.w, session.view_surface->bounds.h,
                                         Renderer3D::render_width(), Renderer3D::render_height());
      impl_->apply_zone_pass(state, frame.camera);
      impl_->select_frame_lights(state, frame);
    }
    const Vec3D beam_eye = billboard_eye(frame.camera);
    auto view = impl_->scene_view(state, frame);
    Weather3DValue weather;
    if(raw) std::swap(weather, view.environment.weather);
    Impl::find_round_shadows(state, frame.camera, state.round_shadows);
    if(!Impl::apply_view(*state.renderer, view, state.round_shadows, error)) return false;
    bool needs_lock = false;
    if(Impl::has_pending_rigs(state, true, needs_lock)) impl_->write_rigs(state, true);
    // Submissions follow the zone mask: a whole room is one contiguous run, so a declined
    // room costs nothing rather than costing a test per draw.
    state.selected.clear();
    for(auto &draw : state.draws) {
      const auto &object = state.objects[draw.object];
      if(!object.alive || !object.mesh.visible || !impl_->submitted(state, draw.object) ||
         !(draw.lod_mask & (1u << object.lod_level))) continue;
      if(draw.material_version!=object.material_version) {
        if(!state.renderer->set_material(draw.instance,draw_texture(object,draw),draw_color(object,draw),error)) return false;
        draw.material_version=object.material_version;
      }
      if(draw.bone_pose || object.parent_object != scene_end) {
        if(!state.renderer->set_affine_transform(draw.instance, draw.world_pose(object.render_world), error)) return false;
      } else {
        Transform3DValue transform;
        if(to_transform3d_value(object.render_transform,transform)) {error=Error3D::InvalidTransform;return false;}
        if(!state.renderer->set_transform(draw.instance,transform,error)) return false;
      }
      // Options and shadow flag follow the component, not the frame: they only change
      // when MeshRenderer3D does, and re-applying them for every draw cost +0.8% of a
      // 125-draw frame on device (measured - the calls, not the Pip3D setters).
      if(draw.options_version!=object.options_version) {
        if(!state.renderer->set_cast_shadows(draw.instance,object.mesh.cast_shadows,error) ||
           !state.renderer->set_render_options(draw.instance,render_options(object,draw),error)) return false;
        draw.options_version=object.options_version;
      }
      if(draw.scroll_mesh && !state.renderer->set_mesh_uv_offset(draw.scroll_mesh,float(object.uv_u),float(object.uv_v),error)) return false;
      state.selected.push_back(draw.instance);
    }
    for(auto &draw:state.rope_draws) {
      const auto &object=state.objects[draw.object];
      if(!object.alive || !object.rope.enabled || !object.rope.visible || !impl_->submitted(state, draw.object)) continue;
      PhysicsRopeNode3D a,b;PhysicsError3D failure;
      if(!state.physics->rope_node(object.rope_handle,draw.segment,a,failure) ||
         !state.physics->rope_node(object.rope_handle,draw.segment+1,b,failure)) {error=Error3D::InvalidHandle;return false;}
      const Vec3D delta{b.position.x-a.position.x,b.position.y-a.position.y,b.position.z-a.position.z};
      const float length=std::hypot(delta.x,delta.y,delta.z);
      // A collapsed segment has no visible volume.
      if(length<=.000001f) continue;
      const Vec3D y{delta.x/length,delta.y/length,delta.z/length};
      const Vec3D reference=std::fabs(y.y)<.9f?Vec3D{0,1,0}:Vec3D{1,0,0};
      Vec3D x{reference.y*y.z-reference.z*y.y,reference.z*y.x-reference.x*y.z,reference.x*y.y-reference.y*y.x};
      const float axis_length=std::hypot(x.x,x.y,x.z);x={x.x/axis_length,x.y/axis_length,x.z/axis_length};
      const Vec3D z{x.y*y.z-x.z*y.y,x.z*y.x-x.x*y.z,x.x*y.y-x.y*y.x};
      const float radius=object.rope.radius;
      Affine3D transform{{x.x*radius,delta.x,z.x*radius,a.position.x,
                          x.y*radius,delta.y,z.y*radius,a.position.y,
                          x.z*radius,delta.z,z.z*radius,a.position.z}};
      if(!state.renderer->set_affine_transform(draw.instance,transform,error)) return false;
      // Segments follow Rope3D's own appearance, so a MeshRenderer3D on the same
      // entity styles only the entity's own meshes, never the rope. Applied when
      // Rope3D changes rather than every frame, like the mesh draws above.
      if(draw.options_version!=object.options_version) {
        if(!state.renderer->set_material(draw.instance,{},Color3D{uint8_t(object.rope.r),uint8_t(object.rope.g),uint8_t(object.rope.b)},error) ||
           !state.renderer->set_cast_shadows(draw.instance,object.rope.cast_shadows,error) ||
           !state.renderer->set_render_options(draw.instance,rope_render_options(object.rope),error)) return false;
        draw.options_version=object.options_version;
      }
      state.selected.push_back(draw.instance);
    }
    state.selected_billboards.clear();
    for(auto &draw:state.billboards) {
      const auto &object=state.objects[draw.object];
      if(!object.alive || !impl_->submitted(state, draw.object)) continue;
      const auto placed=Impl::place_billboard(state,draw,object.render_world,beam_eye);
      if(!placed.shown()) continue;
      if(Impl::texture_outdated(state,draw) && !Impl::upload_billboard(state,draw,error)) return false;
      if(!state.renderer->set_billboard(draw.handle,placed.pose,placed.value,error)) return false;
      state.selected_billboards.push_back(draw.handle);
    }
    if(state.effects.repaint && !Impl::paint_effects(state,error)) return false;
    bool placed_pieces=true;
    Impl::collect_effects(state,state.shown_particles,beam_eye,[&](const auto &piece,const Affine3D &pose,bool carried) {
      MeshRenderOptions3D options;
      options.held_in_front=carried;
      placed_pieces&=state.renderer->set_affine_transform(piece.instance,pose,error) && state.renderer->set_render_options(piece.instance,options,error);
      state.selected.push_back(piece.instance);
    });
    if(!placed_pieces) return false;
    // A raw picture may be warped later, so its particles are drawn over it instead.
    if(!state.renderer->set_particles(raw?ParticleList3D{}:state.shown_particles.particle_list(),error)) return false;
    if(!state.renderer->render_scene(target,state.selected.data(),state.selected.size(),state.selected_billboards.data(),state.selected_billboards.size(),error))
      return false;
    auto layers = Impl::screen_layers(*state.renderer, view, Impl::screen_effects(state));
    layers.weather = weather;
    return finish_frame(layers);
  }

  bool Scene3D::record(ScenePacket3D &packet, Error3D &error, const Camera3DValue *navigation_camera,
                       SceneDynamicFilter3D dynamic) {
    error = Error3D::None;
    packet.epoch = impl_->session->epoch;
    packet.instances.clear();
    packet.billboards.clear();
    packet.overlays.clear();
    packet.clear_particles();
    packet.round_shadows.clear();
    packet.empty = !has_geometry();
    packet.post_fx={};
    if(packet.empty) {
      // The frame is only background, but a warp still compares its camera with the next one.
      static_cast<SceneView3D &>(packet) = SceneView3D();
      if(navigation_camera) packet.camera = *navigation_camera;
      if(impl_->active && !impl_->active->post_fx_objects.empty()) {
        if(!impl_->runtime_values(*impl_->active,error)) return false;
        packet.post_fx=Impl::screen_effects(*impl_->active);
      }
      return true;
    }
    auto &state = *impl_->active;
    // Rope segments read physics nodes while rendering, which a packet cannot carry.
    if(!state.rope_draws.empty()) { error = Error3D::InvalidHandle; return false; }
    Impl::show_held(state, true);
    Impl::FrameValues frame;
    // A packet is drawn as a whole render frame, and its camera is as wide as that.
    frame.shown = float(Renderer3D::screen_height()) / float(Renderer3D::output_scale() * Renderer3D::render_height());
    if(!impl_->frame_values(state, navigation_camera, frame, error)) return false;
    const Vec3D beam_eye = billboard_eye(frame.camera);
    static_cast<SceneView3D &>(packet) = impl_->scene_view(state, frame);
    Impl::find_round_shadows(state, frame.camera, packet.round_shadows);
    packet.post_fx = Impl::screen_effects(state);
    bool needs_lock = false;
    if(Impl::has_pending_rigs(state, true, needs_lock)) {
      // Only skinned vertices live in the renderer; rigid bone poses are read on this thread.
      if(needs_lock) {
        thread_detail::Lock rig_lock(impl_->session->mutex);
        impl_->write_rigs(state, true);
      } else {
        impl_->write_rigs(state, true);
      }
    }
    for(auto &draw : state.draws) {
      const auto &object = state.objects[draw.object];
      if(!object.alive || !object.mesh.visible || !impl_->submitted(state, draw.object) ||
         !(draw.lod_mask & (1u << object.lod_level))) continue;
      if(draw.material_version!=object.material_version) {
        // Material changes are rare, so they go straight to the renderer instead of into every packet.
        thread_detail::Lock renderer_lock(impl_->session->mutex);
        if(!state.renderer->set_material(draw.instance,draw_texture(object,draw),draw_color(object,draw),error)) return false;
        draw.material_version=object.material_version;
      }
      ScenePacket3D::Instance item;
      item.handle = draw.instance;
      if(draw.bone_pose || object.parent_object != scene_end) {
        item.affine = true;
        item.world = draw.world_pose(object.render_world);
      } else if(to_transform3d_value(object.render_transform,item.transform)) {
        error=Error3D::InvalidTransform;return false;
      }
      item.cast_shadows = object.mesh.cast_shadows;
      item.options = render_options(object, draw);
      if(draw.scroll_mesh) {
        item.scroll_mesh=draw.scroll_mesh;
        item.uv_u=float(object.uv_u);item.uv_v=float(object.uv_v);
      }
      packet.instances.push_back(item);
    }
    for(auto &draw:state.billboards) {
      const auto &object=state.objects[draw.object];
      if(!object.alive || !impl_->submitted(state, draw.object)) continue;
      const auto placed=Impl::place_billboard(state,draw,object.render_world,beam_eye);
      if(!placed.shown()) continue;
      if(Impl::texture_outdated(state,draw)) {
        thread_detail::Lock renderer_lock(impl_->session->mutex);
        if(!Impl::upload_billboard(state,draw,error)) return false;
      }
      // A held sprite stays in the picture, where held meshes can hide it.
      if(draw.sprite && !object.carried && dynamic.dynamic && dynamic.dynamic(dynamic.context, object.entity)) {
        const auto &texture = draw.sprite->texture;
        ScenePacket3D::Overlay overlay;
        overlay.world = object.render_world;
        overlay.value = placed.value;
        overlay.pixels = texture.pixels.data();
        overlay.alpha = texture.alpha.empty() ? nullptr : texture.alpha.data();
        overlay.width = texture.width;
        overlay.height = texture.height;
        packet.overlays.push_back(overlay);
        continue;
      }
      packet.billboards.push_back({draw.handle, placed.pose, placed.value});
    }
    if(state.effects.repaint) {
      thread_detail::Lock renderer_lock(impl_->session->mutex);
      if(!Impl::paint_effects(state,error)) return false;
    }
    Impl::collect_effects(state,packet,beam_eye,[&packet](const auto &piece,const Affine3D &pose,bool carried) {
      ScenePacket3D::Instance item;
      item.handle=piece.instance;
      item.affine=true;
      item.world=pose;
      item.options.held_in_front=carried;
      packet.instances.push_back(item);
    });
    return true;
  }

  bool Scene3D::execute(const ScenePacket3D &packet, blit::Surface &surface, uint16_t *depth, Error3D &error) {
    return execute_frame(packet,surface,depth,error,nullptr);
  }

  bool Scene3D::present_layers(blit::Surface &surface, const detail::ScreenLayers3D &layers, Error3D &error, Renderer3D *lanes) {
    return Impl::draw_layers(impl_->active.get(),surface,layers,error,lanes);
  }

  void Scene3D::present_weather(const Weather3DValue &weather, const Camera3DValue &camera, const effects::Band &picture, uint16_t key_offset) noexcept {
    auto *drops = impl_->active ? impl_->active->screen_weather.get() : nullptr;
    effects::View view;
    if(!drops || !weather.enabled || !view.set(camera, picture.width, picture.rows)) return;
    effects::prepare_weather(weather, view, effects::RedBits::Low, *drops);
    effects::draw_weather(picture, *drops, key_offset);
  }

  bool Scene3D::present_view(blit::Surface &view, blit::Surface &screen, const detail::ScreenLayers3D &layers, Error3D &error,
                             Renderer3D *lanes) {
    if(!present_layers(view,layers,error,lanes)) return false;
    upscale3d(reinterpret_cast<const uint16_t *>(view.data), view.row_stride / 2, view.bounds.w, view.bounds.h,
              reinterpret_cast<uint16_t *>(screen.data), screen.row_stride / 2, impl_->upscale_filter);
    return true;
  }

  bool Scene3D::execute_frame(const ScenePacket3D &packet, blit::Surface &surface, uint16_t *depth, Error3D &error, detail::ScreenLayers3D *raw) {
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    error = Error3D::None;
    auto *renderer = impl_->session->renderer.get();
    if(packet.epoch != impl_->session->epoch || !renderer) { error = Error3D::InvalidHandle; return false; }
    if(packet.empty || !impl_->active) {
      if(!Impl::clear_view(*renderer,surface,error)) return false;
    } else {
      if(!Impl::apply_view(*renderer, packet, packet.round_shadows, error)) return false;
      auto &instances = impl_->executed_instances;
      auto &billboards = impl_->executed_billboards;
      instances.clear();
      billboards.clear();
      for(const auto &item : packet.instances) {
        if(item.affine) { if(!renderer->set_affine_transform(item.handle, item.world, error)) return false; }
        else if(!renderer->set_transform(item.handle, item.transform, error)) return false;
        if(!renderer->set_cast_shadows(item.handle, item.cast_shadows, error) ||
           !renderer->set_render_options(item.handle, item.options, error)) return false;
        if(item.scroll_mesh && !renderer->set_mesh_uv_offset(item.scroll_mesh,item.uv_u,item.uv_v,error)) return false;
        instances.push_back(item.handle);
      }
      for(const auto &item : packet.billboards) {
        if(!renderer->set_billboard(item.handle, item.world, item.value, error)) return false;
        billboards.push_back(item.handle);
      }
      if(!renderer->set_particles(packet.particle_list(), error)) return false;
      if(!renderer->render_scene(surface, instances.data(), instances.size(), billboards.data(), billboards.size(), error))
        return false;
    }
    if(depth) {
      const uint16_t *captured = renderer->depth_capture();
      if(!captured) { error = Error3D::InvalidConfig; return false; }
      std::memcpy(depth, captured, size_t(Renderer3D::render_width()) * Renderer3D::render_height() * sizeof(uint16_t));
    }
    const auto layers = Impl::screen_layers(*renderer, packet, packet.post_fx);
    if(raw) { *raw = layers; return true; }
    return present_layers(surface,layers,error);
  }

  bool Scene3D::set_depth_capture(bool enabled, Error3D &error) {
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    if(!impl_->session->ensure(error)) return false;
    return impl_->session->renderer->set_depth_capture(enabled, error);
  }

  const uint16_t *Scene3D::depth_capture() const noexcept {
    const auto &renderer = impl_->session->renderer;
    return renderer ? renderer->depth_capture() : nullptr;
  }

  uint64_t Scene3D::epoch() const noexcept { return impl_->session->epoch; }

  void Scene3D::reset_clock(uint32_t simulation_time) noexcept {
    impl_->clock = simulation_time;
    impl_->clock_seeded = true;
    impl_->remainder = 0;
    impl_->statistics.last_update_steps = 0;
  }
  void Scene3D::update(uint32_t simulation_time) {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
    profile_detail::Scope update_profile(impl_->cpu_profile.update_total);
    const bool profiling=profile_detail::enabled();
#endif
    impl_->statistics.last_update_steps = 0;
    // Reported per update(), like last_update_steps: what this call's fixed steps produced, not what
    // the scene has reported since it loaded.
    impl_->statistics.trigger_events = 0;
    impl_->statistics.moving_ragdolls = 0;
    // Cleared here rather than only inside the pass, so a caller that reads trigger_events() after an
    // update() which refused to step (a restructure needing a reload) sees no events at all instead of
    // the previous update's. The buffer keeps its capacity, so this is free.
    if(impl_->active) {
      impl_->active->trigger_events.clear();
      for(const auto &rig : impl_->active->rigs) rig->player.begin_update();
    }
    if(!impl_->clock_seeded) { reset_clock(simulation_time); return; }
    const uint32_t elapsed = simulation_time - impl_->clock;
    impl_->clock = simulation_time;
    // Rewinding a simulation clock is a reset, not a multi-week catch-up.
    if(elapsed > UINT32_MAX / 2) { impl_->remainder = 0; return; }
    const uint64_t accumulated = uint64_t(impl_->remainder) + elapsed;
    const uint64_t available = accumulated / step_ms;
    const uint32_t steps = static_cast<uint32_t>(std::min<uint64_t>(available, config().max_catch_up_steps));
    impl_->remainder = static_cast<uint32_t>(accumulated % step_ms);
    impl_->statistics.dropped_simulation_ms += (available - steps) * step_ms;
    if(!impl_->active || !impl_->active->runtime) return;
    auto &world = impl_->active->runtime->world();
    auto &state=*impl_->active;
    Error3D validation_error;
    constexpr double radians = 3.14159265358979323846 / 180.0;
    for(uint32_t step = 0; step < steps; ++step) {
      {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope sync_profile(impl_->cpu_profile.update_sync_before);
#endif
        if(!impl_->runtime_values(state,validation_error)) return;
      }
      bool motion_changed=false;
      {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope motion_profile(impl_->cpu_profile.update_motion);
#endif
      world.each<Transform3D, Motion3D>([&](Entity, Transform3D &transform, Motion3D &motion) {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        if(profiling) ++impl_->cpu_profile.motion_rows;
#endif
        if(!motion.enabled) return;
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        if(profiling) ++impl_->cpu_profile.enabled_motions;
#endif
        const char *reason = validate_transform3d(transform);
        if(!reason) reason = validate_motion3d(motion);
        if(reason) { detail::scene_error(impl_->error, {}, 0, reason); return; }
        Transform3D next = transform;
        next.x += motion.velocity_x * step_seconds;
        next.y += motion.velocity_y * step_seconds;
        next.z += motion.velocity_z * step_seconds;
        const double ax = motion.angular_x * radians, ay = motion.angular_y * radians, az = motion.angular_z * radians;
        const double speed = std::sqrt(ax * ax + ay * ay + az * az);
        if(speed > 0) {
          normalize_quaternion3d(next.rotation_x, next.rotation_y, next.rotation_z, next.rotation_w);
          // Half the step angle, for the delta quaternion.
          const double half_step = step_seconds * 0.5;
          const double factor = std::sin(speed * half_step) / speed;
          const double x = ax * factor, y = ay * factor, z = az * factor, w = std::cos(speed * half_step);
          // Angular velocity is local-space; pose post-multiplies delta quaternion.
          const double ox = next.rotation_x, oy = next.rotation_y, oz = next.rotation_z, ow = next.rotation_w;
          next.rotation_x = static_cast<float>(ow * x + ox * w + oy * z - oz * y);
          next.rotation_y = static_cast<float>(ow * y - ox * z + oy * w + oz * x);
          next.rotation_z = static_cast<float>(ow * z + ox * y - oy * x + oz * w);
          next.rotation_w = static_cast<float>(w * ow - x * ox - y * oy - z * oz);
          normalize_quaternion3d(next.rotation_x, next.rotation_y, next.rotation_z, next.rotation_w);
        }
        if(const auto *invalid = validate_transform3d(next)) detail::scene_error(impl_->error, {}, 0, invalid);
        else {
          motion_changed|=!same_transform(transform,next);
          transform=next;
        }
      });
      }
      // The motion loop only writes transforms, and no game code runs in between, so the full poll
      // every step begins with is not repeated.
      if(motion_changed) {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope sync_profile(impl_->cpu_profile.update_sync_after);
#endif
        if(!impl_->motion_values(state,validation_error)) return;
      }
      {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope physics_profile(impl_->cpu_profile.update_physics);
#endif
        if(!simulate_physics(state,impl_->error)) return;
      }
      {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope trigger_profile(impl_->cpu_profile.update_triggers);
#endif
      // TriggerVolume3D overlaps are sampled after the solver, so an event follows the settled pose
      // the step produced rather than the pose the step started from, and a door opened by a player
      // who has already moved through it reacts in the same step it happened.
      if(state.collider_bounds_dirty) refresh_collider_bounds(state);
      run_trigger_pass(state);
      impl_->statistics.trigger_events+=uint32_t(state.trigger_events.size());
      }
      // The view follows the poses the step just settled, and its wall test reads the collider volumes
      // the pass above has already made fresh, so a camera rig costs at most one swept sphere a step.
      {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope rig_view_profile(impl_->cpu_profile.update_camera_rigs);
#endif
      run_camera_rigs(state);
      }
      if(!state.limp_controls.empty()) impl_->follow_limp(state);
      // Bodies fall against the same settled collider poses. Resting ones are skipped.
      if(!state.ragdolls.empty()) {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope ragdoll_profile(impl_->cpu_profile.update_ragdolls);
#endif
        impl_->statistics.moving_ragdolls=step_ragdolls(state);
      }
      if(state.any_effects()) {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope particle_profile(impl_->cpu_profile.update_particles);
#endif
        Impl::step_particles(state,step_ms);
      }
      impl_->sync_audio(state);
      const auto advance_uv=[](double &phase,float speed) {
        if(!speed) return;
        constexpr double seconds=double(step_ms)/1000.0;
        phase+=seconds*speed;
        phase-=std::floor(phase);
      };
      Impl::advance_surroundings(state,world);
      for(const auto index:state.uv_objects) {
        auto &object=state.objects[index];
        if(!object.alive) continue;
        advance_uv(object.uv_u,object.uv_scroll.scroll_u);
        advance_uv(object.uv_v,object.uv_scroll.scroll_v);
      }
      {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope billboard_profile(impl_->cpu_profile.update_billboards);
#endif
      for(auto &draw:state.billboards) if(draw.sprite && state.objects[draw.object].alive) {
        draw.elapsed+=step_ms;
        draw.cell=draw.clip?detail::sprite_clip_cell_at(*draw.clip,draw.elapsed,draw.timing):0;
      }
      }
      {
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
        profile_detail::Scope rig_profile(impl_->cpu_profile.update_rigs);
#endif
      // Only the clock moves here. render() and record() skin the characters they draw, so several
      // steps between two frames cost one skinning pass, and a step never waits for a render thread.
      impl_->advance_rigs(state);
      state.skinned_vertices = 0;
      }
#if defined(BLIT3D_CPU_PROFILE) && BLIT3D_CPU_PROFILE
      if(profiling) ++impl_->cpu_profile.fixed_steps;
#endif
      ++impl_->statistics.last_update_steps;
    }
  }
  bool Scene3D::active() const noexcept { return bool(impl_->active); }
  bool Scene3D::has_3d_entities() const noexcept { return impl_->active && !impl_->active->objects.empty(); }
  bool Scene3D::has_geometry() const noexcept { return impl_->active && Impl::draws_anything(*impl_->active); }
  bool Scene3D::preload_texture(std::string_view texture, SceneError &error) {
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    if(!impl_->active) return detail::scene_error(error, texture, 0, "preload_texture needs a loaded 3D scene");
    try {
      Error3D resource_error = Error3D::None;
      if(!impl_->session->ensure(resource_error) || !impl_->session->named_texture(*impl_->active, nullptr, texture, resource_error))
        return detail::scene_error(error, texture, 0, error_text(resource_error));
    } catch(const ProjectAssetError &exception) {
      return detail::scene_error(error, exception.path, 0, exception.what());
    } catch(const std::bad_alloc &) {
      return detail::scene_error(error, texture, 0, "3D texture preload ran out of memory");
    }
    error = {};
    return true;
  }
  bool Scene3D::preload_reflection(ReflectionLook3D look, std::string_view picture, SceneError &error) {
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    if(!impl_->active) return detail::scene_error(error, picture, 0, "preload_reflection needs a loaded 3D scene");
    error = {};
    if(look <= ReflectionLook3D::None) return true;
    try {
      auto &session = *impl_->session;
      Error3D resource_error = Error3D::None;
      const auto image = look == ReflectionLook3D::Picture ? session.named_image(*impl_->active, nullptr, picture) : nullptr;
      if(!session.ensure(resource_error) || !session.reflection(*impl_->active, look, image, resource_error))
        return detail::scene_error(error, picture, 0, error_text(resource_error));
    } catch(const ProjectAssetError &exception) {
      return detail::scene_error(error, exception.path, 0, exception.what());
    } catch(const std::bad_alloc &) {
      return detail::scene_error(error, picture, 0, "3D reflection preload ran out of memory");
    }
    return true;
  }
  bool Scene3D::preload_sky_picture(std::string_view picture, SceneError &error) { return preload_sky_image(picture, false, error); }
  bool Scene3D::preload_cloud_picture(std::string_view picture, SceneError &error) { return preload_sky_image(picture, true, error); }
  bool Scene3D::preload_sky_image(std::string_view picture, bool clouds, SceneError &error) {
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    if(!impl_->active) return detail::scene_error(error, picture, 0, "Loading a sky image needs a loaded 3D scene");
    error = {};
    try {
      auto &session = *impl_->session;
      Error3D resource_error = Error3D::None;
      if(!session.ensure(resource_error) || !session.sky_image(*impl_->active, nullptr, picture,
        clouds ? GpuTexture::SkyUse::Clouds : GpuTexture::SkyUse::Picture, resource_error))
        return detail::scene_error(error, picture, 0, error_text(resource_error));
    } catch(const ProjectAssetError &exception) {
      return detail::scene_error(error, exception.path, 0, exception.what());
    } catch(const std::bad_alloc &) {
      return detail::scene_error(error, picture, 0, "3D sky preload ran out of memory");
    }
    return true;
  }
  bool Scene3D::view_sky_picture(const Sky3DValue &sky, const Camera3DValue &camera, int width, int height, effects::SkyPicture &picture) const noexcept {
    const auto *renderer = impl_->session->renderer.get();
    return renderer && renderer->view_sky_picture(sky, camera, width, height, picture);
  }
  bool Scene3D::update_texture(std::string_view texture, const Texture3DView &pixels, Error3D &error) {
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    error = Error3D::None;
    if(!impl_->active) { error = Error3D::InvalidHandle; return false; }
    const auto found = impl_->active->texture_names.find(texture);
    if(found == impl_->active->texture_names.end()) { error = Error3D::InvalidHandle; return false; }
    if(!impl_->session->renderer->update_texture(found->second->handle, pixels, error)) return false;
    found->second->modified = true;
    return true;
  }
  Scene3DStats Scene3D::stats() const noexcept {
    auto result = impl_->statistics;
    thread_detail::Lock renderer_lock(impl_->session->mutex);
    if(impl_->session->renderer) result.session = impl_->session->renderer->stats();
    if(impl_->active) {
      result.cpu_resource_bytes = impl_->active->cpu->bytes();
      result.active_draws = static_cast<uint32_t>(impl_->active->draws.size()+impl_->active->rope_draws.size()+impl_->active->billboards.size());
      uint16_t reached = 0;
      for(uint16_t slot = 0; slot < impl_->active->zone_count; ++slot)
        if(impl_->active->visible_zones & (1ull << slot)) ++reached;
      result.visible_zones = reached;
      result.zone_count = impl_->active->zone_count;
      // What the last fixed step actually skinned, so a game can see the bill it is paying rather
      // than guessing from how many characters are on screen.
      result.skinned_vertices = impl_->active->skinned_vertices;
      result.colliders = uint32_t(impl_->active->colliders.size());
      result.triggers = uint32_t(impl_->active->trigger_objects.size());
      impl_->active->particles.count(result.particles, result.dropped_particles);
      impl_->active->effects.count(result.particles, result.dropped_particles);
      for(const auto &mesh : impl_->active->shown_particles.particle_meshes) result.effect_triangles += mesh.index_count / 3;
    }
    return result;
  }
  const SceneError &Scene3D::last_error() const noexcept { return impl_->error; }
  std::shared_ptr<const void> Scene3D::retained_resources() const noexcept {
    const auto *state = impl_->staged ? impl_->staged.get() : impl_->active.get();
    return state ? state->cpu : nullptr;
  }
  size_t Scene3D::retained_resource_bytes() const noexcept {
    const auto *state = impl_->staged ? impl_->staged.get() : impl_->active.get();
    return state ? state->cpu->bytes() : 0;
  }
BLIT3D_VARIANT_END
}
