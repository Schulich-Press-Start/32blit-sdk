#include "component_setup.hpp"

#include "entity_reference.hpp"
#include "registry.hpp"

#include <algorithm>
#include <fstream>

namespace editor {
  namespace {
    bool three_d_component(const std::string &name) {
      if(name.size() < 2 || name.compare(name.size() - 2, 2, "3D") != 0) return false;
      const auto *type = sdk::find_component(name.c_str());
      return type && type->builtin;
    }
    struct Companion { const char *component, *needs; };
    // In the order to report them. The 3D rows follow the checks Scene3D::prepare makes; the 2D rows name what a
    // component silently does nothing without.
    constexpr Companion companions[] = {
      {"MeshRenderer3D", "Transform3D"}, {"Camera3D", "Transform3D"}, {"Light3D", "Transform3D"},
      {"Motion3D", "Transform3D"}, {"Collider3D", "Transform3D"}, {"RigidBody3D", "Transform3D"},
      {"ParticleEmitter3D", "Transform3D"}, {"Vfx3D", "Transform3D"},
      {"Sprite3D", "Transform3D"}, {"Ui3D", "Transform3D"}, {"Decal3D", "Transform3D"}, {"Zone3D", "Transform3D"},
      {"Portal3D", "Transform3D"}, {"Parent3D", "Transform3D"}, {"AudioEmitter3D", "Transform3D"},
      {"LightBeam3D", "Transform3D"}, {"Water3D", "Transform3D"},
      {"Lod3D", "MeshRenderer3D"}, {"Animator3D", "MeshRenderer3D"}, {"UvScroll3D", "MeshRenderer3D"},
      {"Ragdoll3D", "Animator3D"}, {"RoundShadow3D", "Transform3D"},
      {"RigidBody3D", "Collider3D"}, {"Velocity3D", "RigidBody3D"}, {"CameraRig3D", "Camera3D"},
      {"AudioZone3D", "Zone3D"},
      {"Sprite", "Transform2D"}, {"BoxCollider2D", "Transform2D"}, {"ParticleEmitter2D", "Transform2D"},
      {"Vfx2D", "Transform2D"}, {"Door", "BoxCollider2D"},
    };

    struct Required { const char *component, *field, *message; };
    constexpr Required required[] = {
      {"MeshRenderer3D", "mesh", "Choose a mesh to draw."},
      {"Sprite3D", "asset", "Choose a sprite to draw."},
      {"Ui3D", "asset", "Choose a UI layout to draw."},
      {"Decal3D", "texture", "Choose an image to draw."},
      {"AudioEmitter3D", "clip", "Choose a WAV file to play."},
      {"Animator3D", "skeleton", "Choose the skeleton file."},
      {"Animator3D", "animations", "Choose the animations file."},
      {"Joint3D", "a", "Choose body a, the first body to connect."},
      {"Joint3D", "b", "Choose body b, the second body to connect."},
      {"Portal3D", "zone_a", "Choose the room on the first side."},
      {"Portal3D", "zone_b", "Choose the room on the other side."},
      {"ZoneMember3D", "zone", "Choose the room this entity belongs to."},
      {"Sprite", "asset", "Choose a sprite to draw."},
      {"ScreenUi", "asset", "Choose a UI layout to show."},
      {"ParticleEmitter2D", "asset", "Choose an effect to emit."},
      {"Vfx2D", "asset", "Choose an effect to play."},
      {"Vfx3D", "asset", "Choose an effect to play."},
      {"Door", "scene", "Choose the scene this door leads to."},
      {"Door", "arrival", "Choose where the player arrives."},
    };
  }

  bool uses_three_d(const sdk::SceneDocument &scene) {
    for(const auto &object : scene.objects())
      for(auto c = object.first_component; c != sdk::scene_end; c = scene.component(c).next)
        if(three_d_component(scene.type(scene.component(c).type)->name)) return true;
    return false;
  }

  bool uses_three_d(const std::filesystem::path &root, const std::vector<std::string> &scenes) {
    return std::any_of(scenes.begin(), scenes.end(), [&](const std::string &scene) {
      std::ifstream input(root / std::filesystem::u8path(scene));
      // A component is the first word of an indented line.
      for(std::string line; std::getline(input, line);) {
        const auto start = line.find_first_not_of(" \t");
        if(start == line.npos || start == 0) continue;
        if(three_d_component(line.substr(start, line.find_first_of(" \t\r", start) - start))) return true;
      }
      return false;
    });
  }

  const char *component_value(const sdk::SceneDocument &scene, const sdk::SceneObject &object, std::string_view component,
                              const char *field) {
    const auto id = scene.type_id(component);
    const auto *type = id == UINT16_MAX ? nullptr : scene.type(id);
    const auto *info = type ? sdk::find_field(*type, field) : nullptr;
    if(!info) return nullptr;
    const auto member = static_cast<uint8_t>(info - type->fields);
    const auto local = [&](const sdk::SceneObject &owner) -> const char * {
      for(auto c = owner.first_component; c != sdk::scene_end; c = scene.component(c).next) {
        if(scene.component(c).type != id) continue;
        for(auto f = scene.component(c).first_field; f != sdk::scene_end; f = scene.field(f).next)
          if(scene.field(f).field == member) return scene.field(f).value;
      }
      return nullptr;
    };
    if(const auto *value = local(object)) return value;
    if(!*object.base) return nullptr;
    const auto base = scene.find_object(object.base, true);
    return base == sdk::scene_end ? nullptr : local(scene.objects()[base]);
  }

  std::optional<ComponentNeed> component_need(const sdk::SceneDocument &scene, uint32_t object, std::string_view component) {
    if(object >= scene.objects().size()) return std::nullopt;
    const auto &entity = scene.objects()[object];
    for(const auto &entry : companions) {
      if(component != entry.component) continue;
      const std::string_view needs = entry.needs;
      // A prefab has no place of its own: the entity that uses it, or the game that spawns it, can bring one.
      if(entity.prefab && (needs == "Transform2D" || needs == "Transform3D")) continue;
      const auto id = scene.type_id(entry.needs);
      // Scene components include the ones inherited from the entity's prefab.
      if(id != UINT16_MAX && !scene.has_component(entity, id))
        return ComponentNeed{std::string("Needs a ") + entry.needs + " on the same entity.", entry.needs};
    }
    const auto unset = [&](const char *field) {
      const auto *value = component_value(scene, entity, component, field);
      return !value || !*value || value == null_entity_reference;
    };
    for(const auto &entry : required)
      if(component == entry.component && unset(entry.field)) return ComponentNeed{entry.message};
    if(component == "Animator3D" && !unset("upper_clip") && unset("upper_bone"))
      return ComponentNeed{"Choose the upper_bone, the bone where the upper body starts."};
    if(component == "Collider3D") {
      const auto *shape = component_value(scene, entity, component, "shape");
      // PhysicsShape3D::Convex; this file builds without the physics headers.
      if(shape && std::string_view(shape) == "4" && unset("convex_mesh"))
        return ComponentNeed{"Choose the convex mesh, a mesh with 4 to 32 vertices."};
    }
    if(component == "MeshRenderer3D") {
      const auto *look = component_value(scene, entity, component, "reflection");
      // ReflectionLook3D::Picture.
      if(look && std::string_view(look) == "7" && unset("reflection_picture"))
        return ComponentNeed{"Choose the picture to reflect."};
    }
    return std::nullopt;
  }
}
