#pragma once
#include "registry.hpp"
#include "scene.hpp"
#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <vector>

namespace editor {
/// @brief Component descriptions read from a project registry, indexed by component ID.
using SceneMetadataTypes = std::array<sdk::ComponentInfo, sdk::max_components>;
/// @brief Field descriptions for each component in SceneMetadataTypes; each type's `fields` points into this.
using SceneMetadataFields = std::array<std::array<sdk::FieldInfo, sdk::max_component_fields>, sdk::max_components>;

/// @brief Owner of named choices imported from a registry.
///
/// Imported labels must outlive every document and history snapshot borrowing these fields. Native choices already
/// have static storage and need no copy.
struct SceneMetadataChoices {
    /// Label text; a deque so adding labels never moves the ones already borrowed.
    std::deque<std::string> labels;
    /// Choices per (component ID, field index).
    std::map<std::pair<uint16_t, uint8_t>, std::vector<sdk::FieldChoice>> fields;
};

/// @brief Finds the named choice for a stored value, so the inspector can show its name.
/// @param field Field with choices.
/// @param value Stored numeric value.
/// @return The choice, or nullptr when the value has no name.
inline const sdk::FieldChoice *scene_field_choice(const sdk::FieldInfo &field, uint32_t value) {
    for(uint8_t i = 0; i < field.choice_count; ++i)
        if(field.choices[i].value == value) return &field.choices[i];
    return nullptr;
}

/// @brief Builds component and field descriptions from a project's component registry JSON.
///
/// Older registries gain the fields and choices of the native built-in components. The records borrow names from
/// `registry` and imported labels from `choices`; keep both owners and these arrays alive while any authoring snapshot
/// uses them.
/// @param registry Parsed registry; upgraded in place with the native fields it lacks.
/// @param types Receives one entry per component.
/// @param fields Receives each component's fields.
/// @param choices Receives imported named choices.
/// @return Number of components read.
/// @throws std::runtime_error For an unsupported version, too many components or fields, or malformed choices.
inline uint16_t read_scene_metadata(nlohmann::json &registry, SceneMetadataTypes &types, SceneMetadataFields &fields,
                                    SceneMetadataChoices &choices) {
    if(!registry.is_object() || registry.at("version") != 1) throw std::runtime_error("Unsupported component registry version.");
    auto &components = registry.at("components");
    if(!components.is_object() || components.size() > types.size()) throw std::runtime_error("Invalid component registry.");
    for(const char *name : {"Camera2D", "ScreenUi", "Vfx2D", "ParticleEmitter2D", "Door", "Transform3D", "Parent3D", "Sprite3D", "Ui3D", "MeshRenderer3D", "Camera3D", "Light3D", "Motion3D",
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
    for(const char *name : {"Sprite", "MeshRenderer3D", "Light3D", "Sprite3D"}) {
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
    }
    if(const auto collider = components.find("BoxCollider2D"); collider != components.end() &&
       collider->is_object() && !collider->contains("category"))
        (*collider)["category"] = sdk::field_type_name(sdk::FieldType::UInt32);
    const auto choice_root = registry.find("choices");
    if(choice_root != registry.end()) {
        if(!choice_root->is_object()) throw std::runtime_error("Invalid registry choices.");
        for(auto component = choice_root->cbegin(); component != choice_root->cend(); ++component) {
            const auto type = components.find(component.key());
            if(type == components.end() || !type->is_object() || !component->is_object())
                throw std::runtime_error("Invalid registry choices for " + component.key());
            for(auto field = component->cbegin(); field != component->cend(); ++field)
                if(!type->contains(field.key()) || (*type)[field.key()] != sdk::field_type_name(sdk::FieldType::UInt32))
                    throw std::runtime_error("Registry choices require a uint32 field: " + component.key() + "." + field.key());
        }
    }
    choices.fields.clear();
    choices.labels.clear();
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
                    auto &entry = entries[index];
                    entry = {field.key().c_str(), type, 0};
                    const nlohmann::json *imported = nullptr;
                    if(choice_root != registry.end()) {
                        const auto component_choices = choice_root->find(component.key());
                        if(component_choices != choice_root->end()) {
                            const auto field_choices = component_choices->find(field.key());
                            if(field_choices != component_choices->end()) imported = &*field_choices;
                        }
                    }
                    if(imported) {
                        const auto invalid = "Invalid registry choices for " + component.key() + "." + field.key();
                        if(!imported->is_array() || imported->size() > UINT8_MAX) throw std::runtime_error(invalid);
                        auto &values = choices.fields[{count, index}];
                        values.reserve(imported->size());
                        for(const auto &choice : *imported) {
                            if(!choice.is_object()) throw std::runtime_error(invalid);
                            const auto value = choice.find("value"), label = choice.find("name");
                            if(value == choice.end() || !value->is_number_integer() ||
                               (!value->is_number_unsigned() && value->get<int64_t>() < 0) ||
                               value->get<uint64_t>() > UINT32_MAX || label == choice.end() || !label->is_string())
                                throw std::runtime_error(invalid);
                            const auto &text = label->get_ref<const std::string &>();
                            const auto number = value->get<uint32_t>();
                            if(text.empty() || text.find('\0') != text.npos ||
                               std::any_of(values.begin(), values.end(), [&](const auto &existing) { return existing.value == number; }))
                                throw std::runtime_error(invalid);
                            choices.labels.push_back(text);
                            values.push_back({number, choices.labels.back().c_str()});
                        }
                        entry.choices = values.data();
                        entry.choice_count = static_cast<uint8_t>(values.size());
                    } else if(const auto *native = sdk::find_component(component.key().c_str())) {
                        if(const auto *native_field = sdk::find_field(*native, field.key().c_str()); native_field && native_field->type == type) {
                            entry.choices = native_field->choices;
                            entry.choice_count = native_field->choice_count;
                        }
                    }
                    ++index;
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

/// @brief Scene limits for editing in the host editor.
///
/// Keeps the entity and source caps, but allows every registered component and field on each object: host authoring
/// must not inherit the small 2D field budget. These worst-case budgets are megabytes, so they cap growth without
/// reserving it.
/// @param types Component descriptions.
/// @param count Number of entries in `types`.
/// @return Limits for a SceneDocument.
inline sdk::SceneLimits scene_authoring_limits(const sdk::ComponentInfo *types, uint16_t count) {
    sdk::SceneLimits limits{};
    uint32_t field_count = 0;
    for(uint16_t i = 0; i < count; ++i) field_count += types[i].field_count;
    limits.components = std::max(limits.components, limits.objects * count);
    limits.fields = std::max(limits.fields, limits.objects * field_count);
    limits.reserve = false;
    return limits;
}
}
