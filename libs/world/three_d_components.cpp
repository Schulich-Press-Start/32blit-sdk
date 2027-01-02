#include "three_d_components.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

// The shared 3D enum choice labels live in component_choices_3d.hpp, where every
// component carrying one of those fields can see a single specialization.

namespace sdk::detail {
  // LightKind3D is declared by this header, so only Light3D can carry it and this is
  // the only translation unit that needs the labels.
  template<> struct field_choices_of<LightKind3D> {
    static constexpr FieldChoice values[] = {{0, "Directional"}, {1, "Point"}, {2, "Spot"}};
    static constexpr uint8_t count = 3;
  };
  template<> struct field_choices_of<WeatherKind3D> {
    static constexpr FieldChoice values[] = {{0, "Rain"}, {1, "Snow"}};
    static constexpr uint8_t count = 2;
  };
  // CameraRigMode3D is declared here too, so its labels sit beside the component's own.
  template<> struct field_choices_of<CameraRigMode3D> {
    static constexpr FieldChoice values[] = {{0, "FirstPerson"}, {1, "ThirdPersonOrbit"}};
    static constexpr uint8_t count = 2;
  };
}

namespace sdk {
  SDK_COMPONENT(Transform3D, x, y, z, rotation_x, rotation_y, rotation_z, rotation_w, scale_x, scale_y, scale_z);
  SDK_COMPONENT(Parent3D, parent);
  SDK_COMPONENT(MeshRenderer3D, mesh, material, visible, cast_shadows, lighting, texture_mapping, double_sided, filter,
                r, g, b, textured, texture, vertex_colors,
                reflection, reflection_picture, reflection_strength, reflection_r, reflection_g, reflection_b, held_in_front);
  SDK_COMPONENT(Camera3D, fov, near_plane, far_plane, active, projection, view_height, pixel_snap);
  SDK_COMPONENT(Light3D, kind, r, g, b, intensity, range, enabled, cast_shadows, shadow_plane_y, shadow_opacity, ambient,
                angle, softness);
  SDK_COMPONENT(RoundShadow3D, visible, radius, opacity, max_height, feet_y, collision_mask);
  SDK_COMPONENT(Motion3D, velocity_x, velocity_y, velocity_z, angular_x, angular_y, angular_z, enabled);
  SDK_COMPONENT(Sprite3D, asset, clip, width, height, pivot_x, pivot_y, billboard, visible, flip_x, lit,
                r, g, b, opacity, blend, alpha_cutoff, filter, clip_bottom);
  SDK_COMPONENT(Ui3D, asset, width, height, pivot_x, pivot_y, billboard, visible, interactive, lit, opacity, blend, alpha_cutoff);
  SDK_COMPONENT(Zone3D, half_x, half_y, half_z, always_visible);
  SDK_COMPONENT(Portal3D, zone_a, zone_b, width, height, open);
  SDK_COMPONENT(ZoneMember3D, zone);
  SDK_COMPONENT(Lod3D, dist_1, dist_2, mesh_1, mesh_2);
  SDK_COMPONENT(ParticleEmitter3D, enabled, preset, loop, amount, size, speed, life, opacity, own_colors, r, g, b, end_r, end_g, end_b, seed);
  SDK_COMPONENT(Vfx3D, asset, playing, copies, size, amount, speed, opacity, r, g, b, seed);
  SDK_COMPONENT(Decal3D, texture, width, height, pivot_x, pivot_y, visible, lit, r, g, b, opacity,
                alpha_cutoff, blend, filter, depth_bias);
  SDK_COMPONENT(UvScroll3D, scroll_u, scroll_v);
  SDK_COMPONENT(PostFx3D, enabled, bloom_enabled, bloom_threshold, bloom_intensity, exposure, vignette, tint_r, tint_g, tint_b);
  SDK_COMPONENT(Sky3D, enabled, time, day_seconds, sunset_yaw, drive_light, lens_flare,
                sky_r, sky_g, sky_b, horizon_r, horizon_g, horizon_b, ground_r, ground_g, ground_b,
                clouds, cloud_speed, cloud_r, cloud_g, cloud_b, cloud_shade_r, cloud_shade_g, cloud_shade_b,
                cloud_size, cloud_softness, cloud_detail, cloud_picture,
                picture, picture_smooth, picture_yaw, picture_speed, picture_clouds);
  SDK_COMPONENT(Fog3D, enabled, start, end, r, g, b, use_sky_color, skip_hidden);
  SDK_COMPONENT(Weather3D, enabled, kind, amount, wind_x, wind_z);
  SDK_COMPONENT(LightBeam3D, visible, length, start_width, end_width, r, g, b, strength, forward);
  SDK_COMPONENT(Water3D, visible, round, size_x, size_z, r, g, b, clarity, reflection, ripples, speed);
  SDK_COMPONENT(AudioEmitter3D, clip, min_distance, max_distance, volume, loop, play_on_start, spatial);
  SDK_COMPONENT(AudioZone3D, occlusion_damp);
  SDK_COMPONENT(Animator3D, skeleton, animations, clip, speed, loop, enabled, fade_seconds, upper_clip, upper_bone, upper_speed, upper_loop);
  SDK_COMPONENT(Ragdoll3D, limp, gravity, damping, friction, radius, rest_speed, max_seconds, collision_mask, impulse_radius);
  SDK_COMPONENT(CameraRig3D, mode, target, yaw, pitch, min_pitch, max_pitch, eye_height, orbit_distance,
                smoothing, collide_walls, enabled);

  namespace {
    bool bounded(float value) noexcept {
      return std::isfinite(value) && std::fabs(value) <= 1000000;
    }

    const char *billboard_parameters(float width, float height, float pivot_x, float pivot_y,
                                    BillboardMode3D mode, uint32_t opacity, BillboardBlend3D blend, uint32_t cutoff) noexcept {
      if(!bounded(width) || !bounded(height) || width <= 0 || height <= 0)
        return "Billboard dimensions must be finite, positive and at most 1000000 metres.";
      if(!std::isfinite(pivot_x) || !std::isfinite(pivot_y) || pivot_x < 0 || pivot_x > 1 || pivot_y < 0 || pivot_y > 1)
        return "Billboard pivots must be finite and within [0,1].";
      if(mode > BillboardMode3D::Camera) return "Billboard mode must be 0 (fixed), 1 (upright) or 2 (camera-facing).";
      if(opacity > 255 || cutoff > 255 || blend > BillboardBlend3D::Alpha)
        return "Billboard opacity/cutoff must be 0..255 and blend 0 (cutout) or 1 (alpha).";
      return nullptr;
    }

    Vec3D rotated(const Transform3DValue &pose, Vec3D value) noexcept {
      const double x = pose.rotation_x, y = pose.rotation_y;
      const double z = pose.rotation_z, w = pose.rotation_w;
      const double tx = 2 * (y * value.z - z * value.y);
      const double ty = 2 * (z * value.x - x * value.z);
      const double tz = 2 * (x * value.y - y * value.x);
      return {float(value.x + w * tx + y * tz - z * ty),
              float(value.y + w * ty + z * tx - x * tz),
              float(value.z + w * tz + x * ty - y * tx)};
    }
  }

  bool normalize_quaternion3d(float &x, float &y, float &z, float &w) noexcept {
    if(!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(w)) return false;
    const double magnitude = std::max({std::fabs(double(x)), std::fabs(double(y)),
                                       std::fabs(double(z)), std::fabs(double(w))});
    if(magnitude == 0) return false;
    const double sx = x / magnitude, sy = y / magnitude, sz = z / magnitude, sw = w / magnitude;
    const double inverse_length = 1 / std::sqrt(sx * sx + sy * sy + sz * sz + sw * sw);
    x = float(sx * inverse_length);
    y = float(sy * inverse_length);
    z = float(sz * inverse_length);
    w = float(sw * inverse_length);
    return true;
  }

  namespace {
    // Leaves the normalized rotation in x, y, z and w when the transform is valid.
    const char *normalize_transform3d(const Transform3D &value, float &x, float &y, float &z, float &w) noexcept {
      if(!bounded(value.x) || !bounded(value.y) || !bounded(value.z))
        return "Transform3D position must be finite and within +/-1000000 metres.";
      if(!bounded(value.scale_x) || !bounded(value.scale_y) || !bounded(value.scale_z) ||
         value.scale_x <= 0 || value.scale_y <= 0 || value.scale_z <= 0)
        return "Transform3D scale must be finite, positive and at most 1000000.";
      x = value.rotation_x; y = value.rotation_y; z = value.rotation_z; w = value.rotation_w;
      if(!normalize_quaternion3d(x, y, z, w))
        return "Transform3D rotation must be a finite, nonzero XYZW quaternion.";
      return nullptr;
    }
  }

  const char *validate_transform3d(const Transform3D &value) noexcept {
    float x, y, z, w;
    return normalize_transform3d(value, x, y, z, w);
  }

  const char *validate_mesh_renderer3d(const MeshRenderer3D &value) noexcept {
    if(uint32_t(value.lighting) > uint32_t(LightingMode3D::Gouraud))
      return "MeshRenderer3D lighting must be 0 (Unlit), 1 (Flat) or 2 (Gouraud).";
    if(uint32_t(value.texture_mapping) > uint32_t(TextureMapping3D::Affine))
      return "MeshRenderer3D texture_mapping must be 0 (Perspective) or 1 (Affine).";
    if(uint32_t(value.filter) > uint32_t(TextureFilter3D::PixelArt))
      return "MeshRenderer3D filter must be 0 (Nearest) or 1 (PixelArt).";
    if(value.r > 255 || value.g > 255 || value.b > 255)
      return "MeshRenderer3D tint channels r, g and b must be integers between 0 and 255.";
    if(uint32_t(value.reflection) > uint32_t(ReflectionLook3D::Picture))
      return "MeshRenderer3D reflection must be 0 (Material) to 7 (Picture).";
    if(!std::memchr(value.reflection_picture, 0, sizeof(value.reflection_picture)) ||
       (*value.reflection_picture && !valid_project_relative_path(value.reflection_picture)))
      return "MeshRenderer3D reflection_picture must be an empty or project-relative image path.";
    if(value.reflection == ReflectionLook3D::Picture && !*value.reflection_picture)
      return "MeshRenderer3D reflection is Picture, so choose a reflection_picture.";
    if(!(value.reflection_strength >= 0 && value.reflection_strength <= 1))
      return "MeshRenderer3D reflection_strength must be between zero and one.";
    if(value.reflection_r > 255 || value.reflection_g > 255 || value.reflection_b > 255)
      return "MeshRenderer3D reflection tint channels must be integers between 0 and 255.";
    return nullptr;
  }

  const char *validate_camera3d(const Camera3D &value) noexcept {
    if(!std::isfinite(value.fov) || value.fov < 1 || value.fov > 179)
      return "Camera3D fov must be finite and between 1 and 179 degrees.";
    if(!std::isfinite(value.near_plane) || value.near_plane < .001f)
      return "Camera3D near_plane must be finite and at least 0.001 metres.";
    if(!std::isfinite(value.far_plane) || value.far_plane <= value.near_plane ||
       value.far_plane < value.near_plane + .1f || value.far_plane > 1000000)
      return "Camera3D far_plane must be at least near_plane + 0.1 and at most 1000000 metres.";
    if(value.projection > Projection3D::Flat) return "Camera3D projection must be 0 (perspective) or 1 (flat).";
    if(!(value.view_height >= .001f && value.view_height <= 1000000))
      return "Camera3D view_height must be between 0.001 and 1000000 metres.";
    return nullptr;
  }

  const char *validate_light3d(const Light3D &value) noexcept {
    if(value.kind > LightKind3D::Spot) return "Light3D kind must be 0 (directional), 1 (point) or 2 (spot).";
    if(value.r > 255 || value.g > 255 || value.b > 255)
      return "Light3D RGB channels must be integers between 0 and 255.";
    if(!std::isfinite(value.intensity) || value.intensity < 0 || value.intensity > 1000)
      return "Light3D intensity must be finite and between 0 and 1000.";
    if(!std::isfinite(value.range) || value.range <= 0 || value.range > 1000000)
      return "Light3D range must be finite, positive and at most 1000000 metres.";
    if(value.cast_shadows && value.kind != LightKind3D::Directional)
      return "Light3D point-light shadows are unsupported, and spot-light shadows too; only directional kind 0 can cast onto a ground plane.";
    if(!bounded(value.shadow_plane_y))
      return "Light3D shadow_plane_y must be finite and within +/-1000000 metres.";
    if(!std::isfinite(value.shadow_opacity) || value.shadow_opacity < 0 || value.shadow_opacity > 1)
      return "Light3D shadow_opacity must be finite and within [0,1].";
    if(!std::isfinite(value.ambient) || value.ambient < 0 || value.ambient > 2)
      return "Light3D ambient must be finite and within [0,2].";
    if(!(value.angle >= min_spot_angle3d && value.angle <= max_spot_angle3d))
      return "Light3D angle must be between 1 and 160 degrees.";
    if(!(value.softness >= 0 && value.softness <= 1))
      return "Light3D softness must be between 0 and 1.";
    return nullptr;
  }

  const char *validate_motion3d(const Motion3D &value) noexcept {
    if(!std::isfinite(value.velocity_x) || !std::isfinite(value.velocity_y) || !std::isfinite(value.velocity_z))
      return "Motion3D velocity must be finite (metres/sec).";
    if(!std::isfinite(value.angular_x) || !std::isfinite(value.angular_y) || !std::isfinite(value.angular_z))
      return "Motion3D angular velocity must be finite (degrees/sec).";
    return nullptr;
  }

  const char *validate_sprite3d(const Sprite3D &value) noexcept {
    if(!std::memchr(value.asset, 0, sizeof(value.asset)) || (*value.asset && !valid_project_relative_path(value.asset)))
      return "Sprite3D asset must be an empty or project-relative sprite descriptor stem.";
    if(!std::memchr(value.clip, 0, sizeof(value.clip))) return "Sprite3D clip must fit its string field.";
    if(value.r > 255 || value.g > 255 || value.b > 255) return "Sprite3D RGB channels must be 0..255.";
    if(value.filter > TextureFilter3D::PixelArt) return "Sprite3D filter must be 0 (nearest) or 1 (pixel-art).";
    if(!std::isfinite(value.clip_bottom) || value.clip_bottom < 0 || value.clip_bottom > 1)
      return "Sprite3D clip_bottom must be finite and within [0,1].";
    return billboard_parameters(value.width, value.height, value.pivot_x, value.pivot_y,
                                value.billboard, value.opacity, value.blend, value.alpha_cutoff);
  }

  const char *validate_ui3d(const Ui3D &value) noexcept {
    if(!std::memchr(value.asset, 0, sizeof(value.asset)) || (*value.asset && !valid_project_relative_path(value.asset)))
      return "Ui3D asset must be an empty or project-relative UI layout path.";
    return billboard_parameters(value.width, value.height, value.pivot_x, value.pivot_y,
                                value.billboard, value.opacity, value.blend, value.alpha_cutoff);
  }

  const char *validate_zone3d(const Zone3D &value) noexcept {
    if(!bounded(value.half_x) || !bounded(value.half_y) || !bounded(value.half_z) ||
       value.half_x <= 0 || value.half_y <= 0 || value.half_z <= 0)
      return "Zone3D half extents must be finite, positive and at most 1000000 metres.";
    return nullptr;
  }

  const char *validate_portal3d(const Portal3D &value) noexcept {
    // Entity has no operator==: two handles name the same zone when both their slot and
    // their generation match. Two invalid handles match too, and that pair is legal here:
    // SceneDocument::decode leaves every Entity field invalid (the scene reads authored
    // references separately), so this validator sees only live World-side handles. One
    // invalid side is also legal - that is a door onto open, unzoned ground.
    const bool same_zone = value.zone_a.index() == value.zone_b.index() &&
                           value.zone_a.generation() == value.zone_b.generation();
    if(same_zone && bool(value.zone_a)) return "Portal3D needs two different zones.";
    if(!bounded(value.width) || !bounded(value.height) || value.width <= 0 || value.height <= 0)
      return "Portal3D width/height must be finite, positive and at most 1000000 metres.";
    return nullptr;
  }

  const char *validate_camerarig3d(const CameraRig3D &value) noexcept {
    // Every angle is a window the view is held inside, and every distance is a length the eye is
    // placed at, so all of them have to be finite numbers the rig maths can use.
    if(uint32_t(value.mode) > uint32_t(CameraRigMode3D::ThirdPersonOrbit))
      return "CameraRig3D mode must be 0 (FirstPerson) or 1 (ThirdPersonOrbit).";
    if(!bounded(value.yaw) || !bounded(value.pitch) || !bounded(value.min_pitch) || !bounded(value.max_pitch))
      return "CameraRig3D yaw and pitch window must be finite angles in degrees.";
    if(value.min_pitch < -90 || value.max_pitch > 90 || value.min_pitch > value.max_pitch)
      return "CameraRig3D pitch window must sit inside -90 to 90 and not cross over.";
    if(std::fabs(value.yaw) > 360000)
      return "CameraRig3D yaw must stay inside +/-360000 degrees; wrap it rather than accumulating.";
    if(!bounded(value.eye_height) || value.eye_height < 0 || value.eye_height > 1000)
      return "CameraRig3D eye_height must be a height in world units from 0 to 1000.";
    if(!bounded(value.orbit_distance) || value.orbit_distance < 0 || value.orbit_distance > 1000)
      return "CameraRig3D orbit_distance must be a distance in world units from 0 to 1000.";
    if(!bounded(value.smoothing) || value.smoothing < 0 || value.smoothing > 1000)
      return "CameraRig3D smoothing must be a rate in 1/s from 0 (snap) to 1000.";
    return nullptr;
  }

  const char *validate_lod3d(const Lod3D &value) noexcept {
    // A threshold is a distance, so it has to be a real number the scene can compare a
    // camera distance against. dist_2 may sit *before* dist_1 only when one of the two
    // meshes is unused, because that pair is what "mesh_1 is empty" degenerates to; the
    // scene clamps it there rather than refusing a legal one-mesh authoring.
    if(!bounded(value.dist_1) || !bounded(value.dist_2) || value.dist_1 < 0 || value.dist_2 < 0)
      return "Lod3D dist_1 and dist_2 must be finite, non-negative distances in metres.";
    if(!*value.mesh_1 && !*value.mesh_2)
      return "Lod3D needs at least one of mesh_1 or mesh_2.";
    if((*value.mesh_1 && !valid_project_relative_path(value.mesh_1)) ||
       (*value.mesh_2 && !valid_project_relative_path(value.mesh_2)))
      return "Lod3D mesh_1 and mesh_2 must be project-relative .mesh.json paths.";
    if(*value.mesh_1 && *value.mesh_2 && value.dist_2 < value.dist_1)
      return "Lod3D dist_2 must not be closer than dist_1 when both meshes are set.";
    return nullptr;
  }

  const char *validate_decal3d(const Decal3D &value) noexcept {
    if(!std::memchr(value.texture, 0, sizeof(value.texture)) ||
       (*value.texture && !valid_project_relative_path(value.texture)))
      return "Decal3D texture must be an empty or project-relative image path.";
    if(!bounded(value.depth_bias) || value.depth_bias < 0 || value.depth_bias > 10)
      return "Decal3D depth_bias must be a finite distance in metres from 0 to 10.";
    if(value.filter > TextureFilter3D::PixelArt) return "Decal3D filter must be 0 (nearest) or 1 (pixel-art).";
    return billboard_parameters(value.width, value.height, value.pivot_x, value.pivot_y,
                                BillboardMode3D::Fixed, value.opacity, value.blend, value.alpha_cutoff);
  }

  const char *validate_round_shadow3d(const RoundShadow3D &value) noexcept {
    if(!(value.radius > 0 && value.radius <= 1000)) return "RoundShadow3D radius must be more than 0 and at most 1000 metres.";
    if(!(value.opacity >= 0 && value.opacity <= 1)) return "RoundShadow3D opacity must be between 0 and 1.";
    if(!(value.max_height > 0 && value.max_height <= 1000)) return "RoundShadow3D max_height must be more than 0 and at most 1000 metres.";
    if(!(std::fabs(value.feet_y) <= 1000)) return "RoundShadow3D feet_y must be between -1000 and 1000 metres.";
    return nullptr;
  }

  const char *validate_uvscroll3d(const UvScroll3D &value) noexcept {
    return bounded(value.scroll_u) && bounded(value.scroll_v) ? nullptr : "UvScroll3D speeds must be finite and within one million texture repeats per second.";
  }

  ParticleSettings3D to_particle_settings3d(const ParticleEmitter3D &value) noexcept {
    ParticleSettings3D settings;
    settings.preset = value.preset;
    settings.loop = value.loop;
    settings.amount = value.amount;
    settings.size = value.size;
    settings.speed = value.speed;
    settings.life = value.life;
    settings.opacity = value.opacity;
    settings.own_colors = value.own_colors;
    settings.start_color = {uint8_t(value.r), uint8_t(value.g), uint8_t(value.b)};
    settings.end_color = {uint8_t(value.end_r), uint8_t(value.end_g), uint8_t(value.end_b)};
    return settings;
  }

  const char *validate_particle_emitter3d(const ParticleEmitter3D &value) noexcept {
    if(value.r > 255 || value.g > 255 || value.b > 255 || value.end_r > 255 || value.end_g > 255 || value.end_b > 255)
      return "Particle colours must be between 0 and 255.";
    return validate_particle_settings3d(to_particle_settings3d(value));
  }

  const char *validate_vfx3d(const Vfx3D &value) noexcept {
    if(!std::memchr(value.asset,0,sizeof(value.asset)) || (*value.asset && !valid_project_relative_path(value.asset)))
      return "Vfx3D asset must be empty or a project-relative .vfx3d.json path.";
    if(value.copies < 1 || value.copies > 8) return "Vfx3D copies must be between 1 and 8.";
    if(!(value.size >= .01f && value.size <= 100)) return "Vfx3D size must be between 0.01 and 100.";
    if(!(value.amount >= 0 && value.amount <= 4)) return "Vfx3D amount must be between 0 and 4.";
    if(!(value.speed >= 0 && value.speed <= 10)) return "Vfx3D speed must be between 0 and 10.";
    if(!(value.opacity >= 0 && value.opacity <= 1)) return "Vfx3D opacity must be between 0 and 1.";
    if(value.r > 255 || value.g > 255 || value.b > 255) return "Vfx3D colours must be between 0 and 255.";
    return nullptr;
  }

  const char *validate_audio_emitter3d(const AudioEmitter3D &value) noexcept {
    if(!std::memchr(value.clip,0,sizeof(value.clip)) || (*value.clip && !valid_project_relative_path(value.clip)))
      return "AudioEmitter3D clip must be an empty or project-relative WAV path.";
    if(!(value.min_distance>=0 && value.max_distance>value.min_distance && bounded(value.max_distance)))
      return "AudioEmitter3D needs finite distances with 0 <= min_distance < max_distance.";
    if(!(value.volume>=0 && value.volume<=1)) return "AudioEmitter3D volume must be between zero and one.";
    return nullptr;
  }

  const char *validate_audio_zone3d(const AudioZone3D &value) noexcept {
    return value.occlusion_damp>=0 && value.occlusion_damp<=1 ? nullptr : "AudioZone3D occlusion_damp must be between zero and one.";
  }

  const char *validate_post_fx3d(const PostFx3D &value) noexcept {
    if(!(value.bloom_threshold >= 0 && value.bloom_threshold <= 1)) return "PostFx3D bloom_threshold must be between zero and one.";
    if(!(value.bloom_intensity >= 0 && value.bloom_intensity <= 4)) return "PostFx3D bloom_intensity must be between zero and four.";
    if(!(value.exposure >= 0 && value.exposure <= 8)) return "PostFx3D exposure must be between zero and eight.";
    if(!(value.vignette >= 0 && value.vignette <= 1)) return "PostFx3D vignette must be between zero and one.";
    if(value.tint_r > 255 || value.tint_g > 255 || value.tint_b > 255) return "PostFx3D tint channels must be between 0 and 255.";
    return nullptr;
  }

  namespace {
    bool share(float value) noexcept { return value >= 0 && value <= 1; }
    bool size(float value) noexcept { return value > 0 && value <= 1000000; }
  }

  const char *validate_sky3d(const Sky3D &value) noexcept {
    if(!(value.time >= 0 && value.time <= 24)) return "Sky3D time must be between 0 and 24 hours.";
    if(!(value.day_seconds >= 0 && value.day_seconds <= 1000000)) return "Sky3D day_seconds must be between 0 (stopped) and 1000000.";
    if(!bounded(value.sunset_yaw)) return "Sky3D sunset_yaw must be a finite angle in degrees.";
    if(!share(value.clouds)) return "Sky3D clouds must be between zero and one.";
    if(!(std::fabs(value.cloud_speed) <= 1000)) return "Sky3D cloud_speed must be between -1000 and 1000.";
    if(!share(value.lens_flare)) return "Sky3D lens_flare must be between zero and one.";
    for(const uint32_t channel : {value.sky_r, value.sky_g, value.sky_b, value.horizon_r, value.horizon_g, value.horizon_b,
                                  value.cloud_r, value.cloud_g, value.cloud_b, value.cloud_shade_r, value.cloud_shade_g, value.cloud_shade_b, value.ground_r, value.ground_g, value.ground_b})
      if(channel > 255) return "Sky3D colour channels must be between 0 and 255.";
    if(!(value.cloud_size >= .1f && value.cloud_size <= 4)) return "Sky3D cloud_size must be between 0.1 and 4.";
    if(!share(value.cloud_softness)) return "Sky3D cloud_softness must be between zero and one.";
    if(!share(value.cloud_detail)) return "Sky3D cloud_detail must be between zero and one.";
    if(!std::memchr(value.cloud_picture, 0, sizeof(value.cloud_picture)) || (*value.cloud_picture && !valid_project_relative_path(value.cloud_picture)))
      return "Sky3D cloud_picture must be an empty or project-relative image path.";
    if(!std::memchr(value.picture, 0, sizeof(value.picture)) || (*value.picture && !valid_project_relative_path(value.picture)))
      return "Sky3D picture must be an empty or project-relative image path.";
    if(!bounded(value.picture_yaw)) return "Sky3D picture_yaw must be a finite angle in degrees.";
    if(!(std::fabs(value.picture_speed) <= 360)) return "Sky3D picture_speed must be between -360 and 360 degrees per second.";
    return nullptr;
  }

  const char *validate_fog3d(const Fog3D &value) noexcept {
    if(!(value.start >= 0 && value.end > value.start && value.end <= 1000000)) return "Fog3D needs distances with 0 <= start < end.";
    if(value.r > 255 || value.g > 255 || value.b > 255) return "Fog3D colour channels must be between 0 and 255.";
    return nullptr;
  }

  const char *validate_weather3d(const Weather3D &value) noexcept {
    if(value.kind > WeatherKind3D::Snow) return "Weather3D kind must be 0 (rain) or 1 (snow).";
    if(!share(value.amount)) return "Weather3D amount must be between zero and one.";
    if(!(std::fabs(value.wind_x) <= 100 && std::fabs(value.wind_z) <= 100)) return "Weather3D wind must be between -100 and 100 metres per second.";
    return nullptr;
  }

  const char *validate_light_beam3d(const LightBeam3D &value) noexcept {
    if(!size(value.length)) return "LightBeam3D length must be positive and at most 1000000 metres.";
    if(!(value.start_width >= 0 && bounded(value.start_width) && value.end_width >= 0 && bounded(value.end_width) &&
         value.start_width + value.end_width > 0)) return "LightBeam3D needs a width of more than 0 at one end.";
    if(value.r > 255 || value.g > 255 || value.b > 255) return "LightBeam3D colour channels must be between 0 and 255.";
    if(!share(value.strength)) return "LightBeam3D strength must be between zero and one.";
    return nullptr;
  }

  const char *validate_water3d(const Water3D &value) noexcept {
    if(!size(value.size_x) || !size(value.size_z)) return "Water3D sizes must be positive and at most 1000000 metres.";
    if(value.r > 255 || value.g > 255 || value.b > 255) return "Water3D colour channels must be between 0 and 255.";
    if(!share(value.clarity) || !share(value.reflection) || !share(value.ripples))
      return "Water3D clarity, reflection and ripples must be between zero and one.";
    if(!(std::fabs(value.speed) <= 1000)) return "Water3D speed must be between -1000 and 1000.";
    return nullptr;
  }

  const char *validate_animator3d(const Animator3D &value) noexcept {
    // Both rig files are named by the component rather than guessed from the mesh path, because
    // one skeleton can serve several meshes and one mesh can be played from several clip files.
    if(!*value.skeleton || !valid_project_relative_path(value.skeleton))
      return "Animator3D skeleton must be a project-relative .skel.json path.";
    if(!*value.animations || !valid_project_relative_path(value.animations))
      return "Animator3D animations must be a project-relative .anim3d.json path.";
    if(!std::memchr(value.clip, 0, sizeof(value.clip)))
      return "Animator3D clip must be a clip name or empty to hold the rest pose.";
    if(!bounded(value.speed))
      return "Animator3D speed must be a finite multiplier.";
    if(!(value.fade_seconds >= 0 && value.fade_seconds <= 60)) return "Animator3D fade_seconds must be between 0 and 60.";
    if(!std::memchr(value.upper_clip, 0, sizeof(value.upper_clip)) || !std::memchr(value.upper_bone, 0, sizeof(value.upper_bone)))
      return "Animator3D upper_clip and upper_bone must be names from the animations and skeleton files, or empty.";
    if(*value.upper_clip && !*value.upper_bone) return "Animator3D upper_clip needs an upper_bone, the bone where the upper body starts.";
    if(!bounded(value.upper_speed)) return "Animator3D upper_speed must be a finite multiplier.";
    return nullptr;
  }

  const char *validate_ragdoll3d(const Ragdoll3D &value) noexcept {
    if(!(std::fabs(value.gravity) <= 1000))
      return "Ragdoll3D gravity must be between -1000 and 1000 metres per second squared.";
    if(!(value.damping >= 0 && value.damping <= 50)) return "Ragdoll3D damping must be between 0 and 50.";
    if(!(value.friction >= 0 && value.friction <= 10)) return "Ragdoll3D friction must be between 0 and 10.";
    if(!(value.radius >= 0 && value.radius <= 10))
      return "Ragdoll3D radius must be between 0 (automatic) and 10 metres.";
    if(!(value.rest_speed >= 0 && value.rest_speed <= 100))
      return "Ragdoll3D rest_speed must be between 0 and 100 metres per second.";
    if(!(value.max_seconds >= .1f && value.max_seconds <= 600))
      return "Ragdoll3D max_seconds must be between 0.1 and 600 seconds.";
    if(!(value.impulse_radius >= 0 && value.impulse_radius <= 1000))
      return "Ragdoll3D impulse_radius must be between 0 (whole body) and 1000 metres.";
    return nullptr;
  }

  const char *to_zone3d_bounds(const Transform3D &pose, const Zone3D &source,
                               float &min_x, float &min_y, float &min_z,
                               float &max_x, float &max_y, float &max_z) noexcept {
    if(const char *error = validate_transform3d(pose)) return error;
    if(const char *error = validate_zone3d(source)) return error;
    // validate_transform3d above already requires positive finite scale, so the pose can
    // only move and size the box. The rotation is deliberately ignored: a zone is
    // axis-aligned so the pass can test it with the SDK's own box/frustum intersection,
    // and a rotated wall mesh inside the zone is still covered by the box around it.
    const float hx = source.half_x * pose.scale_x;
    const float hy = source.half_y * pose.scale_y;
    const float hz = source.half_z * pose.scale_z;
    min_x = pose.x - hx; max_x = pose.x + hx;
    min_y = pose.y - hy; max_y = pose.y + hy;
    min_z = pose.z - hz; max_z = pose.z + hz;
    return nullptr;
  }

  const char *to_transform3d_value(const Transform3D &source, Transform3DValue &output) noexcept {
    Transform3DValue converted;
    if(const char *error = normalize_transform3d(source, converted.rotation_x, converted.rotation_y,
                                                 converted.rotation_z, converted.rotation_w)) return error;
    converted.position = {source.x, source.y, source.z};
    converted.scale = {source.scale_x, source.scale_y, source.scale_z};
    output = converted;
    return nullptr;
  }

  const char *to_camera3d_value(const Transform3D &pose, const Camera3D &source, Camera3DValue &output) noexcept {
    if(const char *error = validate_camera3d(source)) return error;
    Transform3DValue transform;
    if(const char *error = to_transform3d_value(pose, transform)) return error;
    const auto forward = rotated(transform, {0, 0, -1});
    Camera3DValue converted;
    converted.position = transform.position;
    converted.target = {pose.x + forward.x, pose.y + forward.y, pose.z + forward.z};
    converted.up = rotated(transform, {0, 1, 0});
    converted.fov_degrees = source.fov;
    converted.near_plane = source.near_plane;
    converted.far_plane = source.far_plane;
    converted.projection = source.projection;
    converted.view_height = source.view_height;
    if(!bounded(converted.target.x) || !bounded(converted.target.y) || !bounded(converted.target.z))
      return "Camera3D look target is outside +/-1000000 metres; move the camera away from the boundary.";
    output = converted;
    return nullptr;
  }

  const char *to_light3d_value(const Transform3D &pose, const Light3D &source, Light3DValue &output) noexcept {
    if(const char *error = validate_light3d(source)) return error;
    Transform3DValue transform;
    if(const char *error = to_transform3d_value(pose, transform)) return error;
    Light3DValue converted;
    converted.kind = source.kind;
    converted.position = transform.position;
    converted.direction = rotated(transform, {0, 0, -1});
    converted.color = {uint8_t(source.r), uint8_t(source.g), uint8_t(source.b)};
    converted.intensity = source.intensity;
    converted.range = source.range;
    converted.enabled = source.enabled;
    converted.shadows.enabled = source.enabled && source.cast_shadows && source.intensity > 0;
    converted.shadows.plane_y = source.shadow_plane_y;
    converted.shadows.opacity = source.shadow_opacity;
    converted.ambient = source.ambient;
    converted.angle = source.angle;
    converted.softness = source.softness;
    output = converted;
    return nullptr;
  }
}
