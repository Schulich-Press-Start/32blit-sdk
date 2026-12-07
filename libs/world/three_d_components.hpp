#pragma once

#include "registry.hpp"
#include "../three_d/three_d.hpp" // CPU value types only; no renderer or HAL linkage.

namespace sdk {
  struct Transform3D {
    float x = 0, y = 0, z = 0;
    float rotation_x = 0, rotation_y = 0, rotation_z = 0, rotation_w = 1;
    float scale_x = 1, scale_y = 1, scale_z = 1;
  };

  // Child Transform3D values are local to this entity; null means world space.
  struct Parent3D { Entity parent{}; };

  struct MeshRenderer3D {
    char mesh[path_field_size] = {};
    char material[path_field_size] = {};
    bool visible = true;
    bool cast_shadows = false;
    LightingMode3D lighting = LightingMode3D::Gouraud;
    TextureMapping3D texture_mapping = TextureMapping3D::Perspective;
    bool double_sided = true;
    TextureFilter3D filter = TextureFilter3D::Nearest;
  };

  struct Camera3D {
    float fov = 60, near_plane = .1f, far_plane = 100;
    bool active = true;
  };

  struct Light3D {
    uint32_t kind = 0, r = 255, g = 255, b = 255;
    float intensity = 1, range = 10;
    bool enabled = true;
    bool cast_shadows = false;
    float shadow_plane_y = 0, shadow_opacity = .3f;
  };

  // Translation in metres/sec and local XYZ angular velocity in degrees/sec.
  // Simulation applies this only from Update, never from Render.
  struct Motion3D {
    float velocity_x = 0, velocity_y = 0, velocity_z = 0;
    float angular_x = 0, angular_y = 0, angular_z = 0;
    bool enabled = true;
  };

  // Animated sprite asset in world units; billboard overrides orientation only.
  struct Sprite3D {
    char asset[path_field_size] = {}, clip[string_field_size] = {};
    float width = 1, height = 1, pivot_x = .5f, pivot_y = 0;
    uint32_t billboard = 1;
    bool visible = true, flip_x = false, lit = false;
    uint32_t r = 255, g = 255, b = 255, opacity = 255, blend = 0, alpha_cutoff = 128;
    uint32_t filter = 0; // 0 nearest; 1 bounded pixel-art footprint sampling.
    float clip_bottom = 0; // Normalized fraction removed from the original frame's bottom.
  };

  // Existing .ui.json layout on a world-space surface; the game owns its actions.
  struct Ui3D {
    char asset[path_field_size] = {};
    float width = 2, height = 1, pivot_x = .5f, pivot_y = .5f;
    uint32_t billboard = 0;
    bool visible = true, interactive = true, lit = false;
    uint32_t opacity = 255, blend = 1, alpha_cutoff = 128;
  };

  struct Light3DValue {
    uint32_t kind = 0;
    Vec3D position{}, direction{0, 0, -1};
    Color3D color{};
    float intensity = 1, range = 10;
    bool enabled = true;
    DirectionalShadow3DValue shadows{};
  };

  // nullptr denotes success. These helpers allocate nothing and do not depend
  // on a renderer session. Failure never changes an output value.
  const char *validate_transform3d(const Transform3D &value) noexcept;
  const char *validate_mesh_renderer3d(const MeshRenderer3D &value) noexcept;
  const char *validate_camera3d(const Camera3D &value) noexcept;
  const char *validate_light3d(const Light3D &value) noexcept;
  const char *validate_motion3d(const Motion3D &value) noexcept;
  const char *validate_sprite3d(const Sprite3D &value) noexcept;
  const char *validate_ui3d(const Ui3D &value) noexcept;
  bool normalize_quaternion3d(float &x, float &y, float &z, float &w) noexcept;
  const char *to_transform3d_value(const Transform3D &source, Transform3DValue &output) noexcept;
  const char *to_camera3d_value(const Transform3D &pose, const Camera3D &source, Camera3DValue &output) noexcept;
  const char *to_light3d_value(const Transform3D &pose, const Light3D &source, Light3DValue &output) noexcept;
}
