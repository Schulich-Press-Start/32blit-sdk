#include "prefab_scene.hpp"

#include "component_setup.hpp"
#include "scene_metadata.hpp"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <vector>

namespace editor {
  namespace {
    // What draws something, and then what it needs or what collides. Everything else has no place in a still picture, or
    // names other entities.
    constexpr std::string_view visible[] = {"MeshRenderer3D", "Sprite3D", "Ui3D", "Decal3D", "ParticleEmitter3D", "LightBeam3D", "Water3D"};
    constexpr std::string_view supporting[] = {"Transform3D", "Animator3D", "Light3D", "RigidBody3D", "Collider3D", "CharacterController3D", "TriggerVolume3D"};
    constexpr const char *collision[] = {"Collider3D", "CharacterController3D", "TriggerVolume3D"};

    bool listed(std::string_view name) {
      return std::find(std::begin(visible), std::end(visible), name) != std::end(visible) ||
             std::find(std::begin(supporting), std::end(supporting), name) != std::end(supporting);
    }
  }

  bool build_prefab_scene(const sdk::SceneDocument &source, uint32_t prefab, const sdk::ComponentInfo *types, uint16_t count,
                          PrefabScene &out) {
    out.object = sdk::scene_end;
    out.reason.clear();
    sdk::SceneDocument document(scene_authoring_limits(types, count));
    const auto light = source.type_id("Light3D");
    const bool lit = light != UINT16_MAX && source.has_component(source.objects()[prefab], light);
    static constexpr std::string_view empty = "scene 1 Prefab\n", lamp = "scene 1 Prefab\nentity light\n"
      "  Transform3D rotation_x=-0.25 rotation_y=0.35 rotation_w=0.9027735\n  Light3D ambient=0.6\n";
    std::string_view text = lit || light == UINT16_MAX ? empty : lamp;
    sdk::SceneReader reader;
    reader.context = &text;
    reader.read = [](void *context, std::string_view, std::string_view &contents) {
      contents = *static_cast<std::string_view *>(context);
      return true;
    };
    sdk::SceneError error;
    const auto fail = [&] { out.reason = error.message; return false; };
    if(!sdk::read_scene_authoring(document, "prefab.scene", reader, error, types, count)) return fail();
    const auto object = uint32_t(document.objects().size());
    if(!document.add_object("prefab", {}, false, error)) return fail();
    std::vector<uint16_t> shown;
    bool copied = true;
    source.for_each_component(source.objects()[prefab], [&](const sdk::SceneComponent &component) {
      const auto &type = types[component.type];
      if(!copied || !listed(type.name)) return;
      shown.push_back(component.type);
      copied = document.edit_component(object, component.type, true, error);
      source.for_each_field(component, [&](const sdk::SceneField &field) {
        if(!copied || type.fields[field.field].type == sdk::FieldType::Entity) return;
        const std::string_view value = field.value;
        copied = document.edit_field(object, component.type, field.field, &value, error);
      });
    });
    // The entity that uses a prefab often brings its position, so a prefab without one stands at the origin.
    const auto transform = document.type_id("Transform3D");
    if(copied && transform != UINT16_MAX && !document.has_component(document.objects()[object], transform)) copied = document.edit_component(object, transform, true, error);
    if(!copied) return fail();
    // Leave out what is unfinished, so that the rest can still be seen. That can make another component unfinished.
    for(bool again = true; again;) {
      again = false;
      for(auto at = shown.begin(); at != shown.end(); ++at) {
        const auto need = component_need(document, object, types[*at].name);
        if(!need) continue;
        out.reason += (out.reason.empty() ? "" : "\n") + std::string(types[*at].name) + ": " + need->message;
        if(!document.edit_component(object, *at, false, error)) return fail();
        shown.erase(at);
        again = true;
        break;
      }
    }
    const auto has = [&](std::string_view name) {
      return std::any_of(shown.begin(), shown.end(), [&](uint16_t id) { return name == types[id].name; });
    };
    if(out.reason.empty() && std::none_of(std::begin(visible), std::end(visible), has))
      out.reason = std::any_of(std::begin(collision), std::end(collision), has) ? "This prefab has no model or sprite. Only its collision is shown."
                                                                               : "This prefab has no model or sprite, so there is nothing to show.";
    out.document.restore_from(document);
    out.object = object;
    return true;
  }
}
