/// @file component_choices_3d.hpp
/// @brief Named choices for the 3D value enums carried by built-in components.
///
/// A `field_choices_of` specialization must be declared before every use in every
/// translation unit, so these labels live here rather than in one component's .cpp:
/// MeshRenderer3D, Sprite3D and Ui3D reach them through three_d_components.hpp, and
/// Rope3D through physics_3d_components.hpp. Including this header from both is what
/// keeps them one definition. Only enums libs/three_d declares belong here; the
/// LightKind3D labels stay in three_d_components.cpp beside that component.
#pragma once

#include "registry.hpp"
#include "../three_d/three_d.hpp"
#include "../three_d/particle_settings_3d.hpp"

namespace sdk::detail {
  template<> struct field_choices_of<LightingMode3D> {
    static constexpr FieldChoice values[] = {{0, "Unlit"}, {1, "Flat"}, {2, "Gouraud"}};
    static constexpr uint8_t count = 3;
  };
  template<> struct field_choices_of<TextureMapping3D> {
    static constexpr FieldChoice values[] = {{0, "Perspective"}, {1, "Affine"}};
    static constexpr uint8_t count = 2;
  };
  template<> struct field_choices_of<TextureFilter3D> {
    static constexpr FieldChoice values[] = {{0, "Nearest"}, {1, "PixelArt"}};
    static constexpr uint8_t count = 2;
  };
  template<> struct field_choices_of<ReflectionLook3D> {
    static constexpr FieldChoice values[] = {{0, "Material"}, {1, "None"}, {2, "Chrome"}, {3, "Gold"},
                                             {4, "Copper"}, {5, "DarkSteel"}, {6, "Sky"}, {7, "Picture"}};
    static constexpr uint8_t count = 8;
  };
  template<> struct field_choices_of<Projection3D> {
    static constexpr FieldChoice values[] = {{0, "Perspective"}, {1, "Flat"}};
    static constexpr uint8_t count = 2;
  };
  template<> struct field_choices_of<BillboardMode3D> {
    static constexpr FieldChoice values[] = {{0, "Fixed"}, {1, "AxialY"}, {2, "Camera"}};
    static constexpr uint8_t count = 3;
  };
  template<> struct field_choices_of<BillboardBlend3D> {
    static constexpr FieldChoice values[] = {{0, "Cutout"}, {1, "Alpha"}};
    static constexpr uint8_t count = 2;
  };
  template<> struct field_choices_of<ParticlePreset3D> {
    static constexpr FieldChoice values[] = {{0, "Fire"}, {1, "Smoke"}, {2, "Sparks"}, {3, "Steam"}, {4, "Explosion"}};
    static constexpr uint8_t count = 5;
  };
}
