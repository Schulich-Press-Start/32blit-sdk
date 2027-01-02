#pragma once

#include "registry.hpp"
#include "three_d_components.hpp"
#include "physics_3d_components.hpp"

namespace sdk {
  /// @brief The default value of a built-in component, for showing defaults and resetting fields in tools.
  /// Only built-ins are safe to instantiate here; reflection does not expose
  /// a constructor for arbitrary game components.
  /// @param info A registered component.
  /// @return A static default-constructed instance, or nullptr for a game-defined component.
  inline const void *builtin_component_defaults(const ComponentInfo &info) {
    static constexpr Name name{};
    static constexpr Transform2D transform{};
    static constexpr BoxCollider2D box{};
    static constexpr Sprite sprite{};
    static constexpr Camera2D camera{};
    static constexpr ScreenUi screen_ui{};
    static constexpr ParticleEmitter2D particles{};
    static constexpr Vfx2D vfx{};
    static constexpr Door door{};
    static constexpr Transform3D transform3d{};
    static constexpr MeshRenderer3D mesh3d{};
    static constexpr Camera3D camera3d{};
    static constexpr Light3D light3d{};
    static constexpr Motion3D motion3d{};
    static constexpr Parent3D parent3d{};
    static constexpr Sprite3D sprite3d{};
    static constexpr Ui3D ui3d{};
    static constexpr RigidBody3D rigid_body3d{};
    static constexpr Collider3D collider3d{};
    static constexpr Velocity3D velocity3d{};
    static constexpr Joint3D joint3d{};
    static constexpr Rope3D rope3d{};
    static constexpr BuoyancyZone3D buoyancy3d{};
    static constexpr Zone3D zone3d{};
    static constexpr Portal3D portal3d{};
    static constexpr ZoneMember3D zone_member3d{};
    static constexpr Lod3D lod3d{};
    static constexpr ParticleEmitter3D particle_emitter3d{};
    static constexpr Vfx3D vfx3d{};
    static constexpr Decal3D decal3d{};
    static constexpr UvScroll3D uvscroll3d{};
    static constexpr PostFx3D post_fx3d{};
    static constexpr Sky3D sky3d{};
    static constexpr Fog3D fog3d{};
    static constexpr Weather3D weather3d{};
    static constexpr LightBeam3D light_beam3d{};
    static constexpr Water3D water3d{};
    static constexpr AudioEmitter3D audio_emitter3d{};
    static constexpr AudioZone3D audio_zone3d{};
    static constexpr RoundShadow3D round_shadow3d{};
    static constexpr Animator3D animator3d{};
    static constexpr Ragdoll3D ragdoll3d{};
    static constexpr CameraRig3D camera_rig3d{};
    static constexpr CharacterController3D character3d{};
    static constexpr TriggerVolume3D trigger3d{};
    if(&info == component_info<Name>()) return &name;
    if(&info == component_info<Transform2D>()) return &transform;
    if(&info == component_info<BoxCollider2D>()) return &box;
    if(&info == component_info<Sprite>()) return &sprite;
    if(&info == component_info<Camera2D>()) return &camera;
    if(&info == component_info<ScreenUi>()) return &screen_ui;
    if(&info == component_info<ParticleEmitter2D>()) return &particles;
    if(&info == component_info<Vfx2D>()) return &vfx;
    if(&info == component_info<Door>()) return &door;
    if(&info == component_info<Transform3D>()) return &transform3d;
    if(&info == component_info<MeshRenderer3D>()) return &mesh3d;
    if(&info == component_info<Camera3D>()) return &camera3d;
    if(&info == component_info<Light3D>()) return &light3d;
    if(&info == component_info<Motion3D>()) return &motion3d;
    if(&info == component_info<Parent3D>()) return &parent3d;
    if(&info == component_info<Sprite3D>()) return &sprite3d;
    if(&info == component_info<Ui3D>()) return &ui3d;
    if(&info == component_info<RigidBody3D>()) return &rigid_body3d;
    if(&info == component_info<Collider3D>()) return &collider3d;
    if(&info == component_info<Velocity3D>()) return &velocity3d;
    if(&info == component_info<Joint3D>()) return &joint3d;
    if(&info == component_info<Rope3D>()) return &rope3d;
    if(&info == component_info<BuoyancyZone3D>()) return &buoyancy3d;
    if(&info == component_info<Zone3D>()) return &zone3d;
    if(&info == component_info<Portal3D>()) return &portal3d;
    if(&info == component_info<ZoneMember3D>()) return &zone_member3d;
    if(&info == component_info<Lod3D>()) return &lod3d;
    if(&info == component_info<ParticleEmitter3D>()) return &particle_emitter3d;
    if(&info == component_info<Vfx3D>()) return &vfx3d;
    if(&info == component_info<Decal3D>()) return &decal3d;
    if(&info == component_info<UvScroll3D>()) return &uvscroll3d;
    if(&info == component_info<PostFx3D>()) return &post_fx3d;
    if(&info == component_info<Sky3D>()) return &sky3d;
    if(&info == component_info<Fog3D>()) return &fog3d;
    if(&info == component_info<Weather3D>()) return &weather3d;
    if(&info == component_info<LightBeam3D>()) return &light_beam3d;
    if(&info == component_info<Water3D>()) return &water3d;
    if(&info == component_info<AudioEmitter3D>()) return &audio_emitter3d;
    if(&info == component_info<AudioZone3D>()) return &audio_zone3d;
    if(&info == component_info<RoundShadow3D>()) return &round_shadow3d;
    if(&info == component_info<Animator3D>()) return &animator3d;
    if(&info == component_info<Ragdoll3D>()) return &ragdoll3d;
    if(&info == component_info<CameraRig3D>()) return &camera_rig3d;
    if(&info == component_info<CharacterController3D>()) return &character3d;
    if(&info == component_info<TriggerVolume3D>()) return &trigger3d;
    return nullptr;
  }
}
