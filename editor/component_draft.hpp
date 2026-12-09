#pragma once
#include "registry.hpp"
#include <cstring>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace editor {
using ComponentFields = std::vector<std::pair<std::string, std::string>>;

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

// A revision refresh rebases untouched fields only. An Apply emits a sparse delta;
// equal-valued pinning is a separate, explicit field action in the inspector.
template<class T> class ComponentDraft {
public:
  struct RawField {
    std::string text,original;
    bool pending() const {return text!=original;}
  };
  T value{};
  std::string error;
  std::map<std::string,RawField,std::less<>> raw;
  bool loaded=false;
  bool has_pending_raw() const {for(const auto &[name,field]:raw) if(field.pending()) return true;return false;}
  size_t changed_count() const {
    if(!loaded) return 0;
    const auto *type=sdk::component_info<T>();size_t count=0;
    for(uint8_t i=0;i<type->field_count;++i) if(!equal(value,original_,type->fields[i])) ++count;
    return count;
  }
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
  bool pending() const {return loaded && (!error.empty() || has_pending_raw() || changed_count()!=0);}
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
  void applied() {original_=value;error.clear();}
  void discard_field(std::string_view name) {
    const auto *field=sdk::find_field(*sdk::component_info<T>(),std::string(name).c_str());
    if(field) std::memcpy(reinterpret_cast<char *>(&value)+field->offset,reinterpret_cast<const char *>(&original_)+field->offset,storage_size(field->type));
    const auto found=raw.find(name);if(found!=raw.end()) raw.erase(found);error.clear();
  }
  void discard() {value=original_;raw.clear();error.clear();}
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
