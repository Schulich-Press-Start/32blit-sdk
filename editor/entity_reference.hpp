#pragma once

/// @file entity_reference.hpp
/// The scene text the inspector writes into `FieldType::Entity` fields, and how it reads a value back.

#include "scene.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace editor {
  /// @brief Scene text for an Entity field with no target.
  inline constexpr std::string_view null_entity_reference = "null";

  /// @brief What an Entity field value points at in a scene document.
  struct EntityReference {
    enum class State : uint8_t { None, Placed, Missing };
    State state = State::None;
    /// Index of the placed entity when `state` is Placed; otherwise scene_end.
    uint32_t object = sdk::scene_end;
    /// The referenced key without '@' (the whole value when it lacks '@'); empty for None.
    std::string_view key;
  };

  /// @brief Classifies an Entity field value the way the scene parser resolves it.
  /// @param scene Document whose placed entities are valid targets; prefabs are never targets.
  /// @param value Field text: blank or `null` is None, `@key` naming a placed entity is Placed, anything else Missing.
  inline EntityReference resolve_entity_reference(const sdk::SceneDocument &scene, std::string_view value) {
    if(value.empty() || value == null_entity_reference) return {};
    if(value.front() != '@') return {EntityReference::State::Missing, sdk::scene_end, value};
    const auto key = value.substr(1);
    const auto object = scene.find_object(key, false);
    return {object == sdk::scene_end ? EntityReference::State::Missing : EntityReference::State::Placed, object, key};
  }

  /// @brief Scene text referencing a placed entity, as the parser reads it.
  /// @param key Entity key without '@'.
  /// @return `@key`.
  inline std::string entity_reference_value(std::string_view key) {
    std::string value;
    value.reserve(key.size() + 1);
    value += '@';
    value += key;
    return value;
  }
}
