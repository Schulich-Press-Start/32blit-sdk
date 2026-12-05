#pragma once
#include "registry.hpp"
#include "scene.hpp"
#include <algorithm>
#include <array>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

namespace editor {
using SceneMetadataTypes = std::array<sdk::ComponentInfo, sdk::max_components>;
using SceneMetadataFields = std::array<std::array<sdk::FieldInfo, sdk::max_component_fields>, sdk::max_components>;

// Records borrow names from registry; keep that JSON and these arrays alive
// until every authoring document/history snapshot using them is released.
inline uint16_t read_scene_metadata(nlohmann::json &registry, SceneMetadataTypes &types, SceneMetadataFields &fields) {
    if(!registry.is_object() || registry.at("version") != 1) throw std::runtime_error("Unsupported component registry version.");
    auto &components = registry.at("components");
    if(!components.is_object() || components.size() > types.size()) throw std::runtime_error("Invalid component registry.");
    for(const char *name : {"Camera2D", "ScreenUi", "Transform3D", "Parent3D", "Sprite3D", "Ui3D", "MeshRenderer3D", "Camera3D", "Light3D", "Motion3D",
                            "RigidBody3D", "Collider3D", "Velocity3D", "Joint3D", "Rope3D", "BuoyancyZone3D"}) {
        if(components.contains(name)) continue;
        if(const auto *native = sdk::find_component(name)) {
            if(components.size() == types.size()) throw std::runtime_error("Component registry is full; cannot add built-ins.");
            auto values = nlohmann::json::object();
            for(uint8_t i = 0; i < native->field_count; ++i)
                values[native->fields[i].name] = sdk::field_type_name(native->fields[i].type);
            components[name] = std::move(values);
        }
    }
    // Native built-ins gain optional fields without requiring each 2D project's
    // custom exporter to compile the complete 3D runtime first.
    for(const char *name : {"MeshRenderer3D", "Light3D", "Sprite3D"}) {
        auto component = components.find(name);
        const auto *native = sdk::find_component(name);
        if(component == components.end() || !component->is_object() || !native) continue;
        for(uint8_t i = 0; i < native->field_count; ++i) {
            const auto &field = native->fields[i];
            if(!component->contains(field.name)) (*component)[field.name] = sdk::field_type_name(field.type);
        }
    }
    if(const auto sprite = components.find("Sprite"); sprite != components.end() && sprite->is_object()) {
        if(const auto asset = sprite->find("asset"); asset != sprite->end() && *asset == "string")
            *asset = sdk::field_type_name(sdk::FieldType::Path);
        if(!sprite->contains("layer")) (*sprite)["layer"] = sdk::field_type_name(sdk::FieldType::Int32);
        if(!sprite->contains("flip_x")) (*sprite)["flip_x"] = sdk::field_type_name(sdk::FieldType::Bool);
    }
    if(const auto collider = components.find("BoxCollider2D"); collider != components.end() &&
       collider->is_object() && !collider->contains("category"))
        (*collider)["category"] = sdk::field_type_name(sdk::FieldType::UInt32);
    uint16_t count = 0;
    for(auto component = components.cbegin(); component != components.cend(); ++component, ++count) {
        auto &entries = fields[count];
        if(!component->is_object() || component->size() > entries.size()) throw std::runtime_error("Invalid fields for " + component.key());
        uint8_t index = 0;
        for(auto field = component->cbegin(); field != component->cend(); ++field) {
            const auto &name = field->get_ref<const std::string &>();
            bool known = false;
            for(const auto type : {sdk::FieldType::Bool, sdk::FieldType::Int32, sdk::FieldType::UInt32,
                                  sdk::FieldType::Float, sdk::FieldType::String, sdk::FieldType::Entity, sdk::FieldType::Path}) {
                if(name == sdk::field_type_name(type)) {
                    entries[index++] = {field.key().c_str(), type, 0};
                    known = true;
                    break;
                }
            }
            if(!known) throw std::runtime_error("Unsupported registry field type: " + name);
        }
        types[count] = {component.key().c_str(), count, 0, entries.data(), index};
    }
    return count;
}

// Keep the entity/source caps, but allow every registered component and field
// on each object. Host authoring must not inherit the small 2D field budget.
inline sdk::SceneLimits scene_authoring_limits(const sdk::ComponentInfo *types, uint16_t count) {
    sdk::SceneLimits limits{};
    uint32_t field_count = 0;
    for(uint16_t i = 0; i < count; ++i) field_count += types[i].field_count;
    limits.components = std::max(limits.components, limits.objects * count);
    limits.fields = std::max(limits.fields, limits.objects * field_count);
    return limits;
}
}
