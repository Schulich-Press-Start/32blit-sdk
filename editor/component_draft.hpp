#pragma once
#include "registry.hpp"
#include <cstring>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace editor {
/// @brief Field name and formatted value pairs, in reflection order, as written to a scene or sent to the bridge.
using ComponentFields = std::vector<std::pair<std::string, std::string>>;

/// @brief Formats every reflected field of a component.
/// @tparam T Registered component type.
/// @param value Component to format.
/// @return One pair per field.
/// @throws std::runtime_error When T has no reflection or a field value cannot be formatted.
template<class T> ComponentFields component_fields(const T &value) {
  const auto *type = sdk::component_info<T>();
  if(!type) throw std::runtime_error("Component reflection is unavailable.");
  ComponentFields result;
  result.reserve(type->field_count);
  for(uint8_t i = 0; i < type->field_count; ++i) {
    const auto &field = type->fields[i];
    char text[sdk::max_value_text];
    const auto size = sdk::format_value(field.type, reinterpret_cast<const char *>(&value) + field.offset, text, sizeof(text));
    if(size < 0) throw std::runtime_error(std::string(type->name) + "." + field.name + " cannot be represented.");
    result.emplace_back(field.name, std::string(text, static_cast<size_t>(size)));
  }
  return result;
}

/// @brief Unapplied inspector edits to one component.
///
/// A new document revision rebases the untouched fields; Apply emits only the fields changed from the effective
/// component, so prefab instances stay sparse.
/// @tparam T Registered component type.
template<class T> class ComponentDraft {
public:
  /// Component as shown and edited in the inspector.
  T value{};
  /// Validation message from the caller; makes the draft pending until cleared.
  std::string error;
  /// False until the first refresh().
  bool loaded=false;
  /// @brief Counts fields that differ from the effective component.
  /// @return Number of edited fields; 0 before the first refresh().
  size_t changed_count() const {
    if(!loaded) return 0;
    const auto *type=sdk::component_info<T>();size_t count=0;
    for(uint8_t i=0;i<type->field_count;++i) if(!equal(value,original_,type->fields[i])) ++count;
    return count;
  }
  /// @brief The edited fields, formatted for saving.
  /// @return Only fields that differ from the effective component.
  /// @throws std::runtime_error When an edited value cannot be formatted, such as a non-finite float.
  ComponentFields changes() const {
    ComponentFields result;const auto count=changed_count();if(!count) return result;result.reserve(count);
    const auto *type=sdk::component_info<T>();
    for(uint8_t i=0;i<type->field_count;++i) {
      const auto &field=type->fields[i];if(equal(value,original_,field)) continue;
      char text[sdk::max_value_text];
      const auto size=sdk::format_value(field.type,reinterpret_cast<const char *>(&value)+field.offset,text,sizeof(text));
      if(size<0) throw std::runtime_error(std::string(type->name)+"."+field.name+": invalid value; correct or discard this draft.");
      result.emplace_back(field.name,std::string(text,size_t(size)));
    }
    return result;
  }
  /// @brief Reports whether the draft holds edits or an error.
  /// @return True when Apply or Discard is needed.
  bool pending() const {return loaded && (!error.empty() || changed_count()!=0);}
  /// @brief Adopts a new effective component, keeping every edited field as typed.
  /// @param effective The component as the document now resolves it, including prefab inheritance.
  void refresh(const T &effective) {
    T merged=effective;
    if(loaded) {
      const auto *type=sdk::component_info<T>();
      for(uint8_t i=0;i<type->field_count;++i) {
        const auto &field=type->fields[i];if(equal(value,original_,field)) continue;
        // Copy the authored channel, not a parsed serialization: even invalid
        // intermediate numeric input must survive unrelated document revisions.
        std::memcpy(reinterpret_cast<char *>(&merged)+field.offset,reinterpret_cast<const char *>(&value)+field.offset,storage_size(field.type));
      }
    }
    original_=effective;value=merged;loaded=true;
  }
  /// @brief Marks the current value as saved, after the caller wrote changes().
  void applied() {original_=value;error.clear();}
  /// @brief Reverts one field to the effective value and clears the error.
  /// @param name Reflected field name; unknown names only clear the error.
  void discard_field(std::string_view name) {
    const auto *field=sdk::find_field(*sdk::component_info<T>(),std::string(name).c_str());
    if(field) std::memcpy(reinterpret_cast<char *>(&value)+field->offset,reinterpret_cast<const char *>(&original_)+field->offset,storage_size(field->type));
    error.clear();
  }
  /// @brief Reverts every field and clears the error.
  void discard() {value=original_;error.clear();}
private:
  static size_t storage_size(sdk::FieldType type) {
    const auto text=sdk::text_field_size(type);
    return text?size_t(text):type==sdk::FieldType::Bool?sizeof(bool):type==sdk::FieldType::Entity?sizeof(sdk::Entity):sizeof(uint32_t);
  }
  static bool equal(const T &a,const T &b,const sdk::FieldInfo &field) {
    const auto *left=reinterpret_cast<const char *>(&a)+field.offset,*right=reinterpret_cast<const char *>(&b)+field.offset;
    return sdk::text_field_size(field.type)?std::strcmp(left,right)==0:std::memcmp(left,right,storage_size(field.type))==0;
  }
  T original_{};
};
}
