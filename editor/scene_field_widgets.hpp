#pragma once

#include "scene_preview.hpp"
#include "toolbar.hpp"

#include <imgui.h>
// Custom combo previews render literal names.
#include <imgui_internal.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Inspector field pickers shared by the source files of ScenePreview.
namespace editor {
  class Documents;

  /// @brief The default the component registry exports for a field.
  /// @param registry Parsed registry.json.
  /// @param type Component name.
  /// @param field Field name.
  /// @return The default value text, or null when the registry has none.
  const std::string *exported_default(const nlohmann::json &registry, const char *type, const char *field);

  /// @brief Finds a field by name and type.
  /// @param type Component.
  /// @param name Field name.
  /// @param kind Required type.
  /// @return The field, or null when it is missing or has another type.
  const sdk::FieldInfo *typed_field(const sdk::ComponentInfo &type, const char *name, sdk::FieldType kind);

  /// @brief The default value text of a field: the registry's export, else the built-in component's default.
  /// @param registry Parsed registry.json.
  /// @param type Component.
  /// @param field Field of the component.
  /// @param buffer Storage for a formatted built-in default.
  /// @return The value text, or null when no default is known.
  const char *field_default(const nlohmann::json &registry, const sdk::ComponentInfo &type,
                            const sdk::FieldInfo &field, char (&buffer)[sdk::max_value_text]);

  /// @brief The order the inspector shows a component's fields in: as the SDK declares them, so related fields such as
  /// r, g and b stay together, then any others in the registry's order.
  /// @param type Component.
  /// @return Field indexes; only the first field_count entries are used.
  std::array<uint8_t, sdk::max_component_fields> field_order(const sdk::ComponentInfo &type);

  /// @brief Where a field's current value comes from.
  enum class FieldOrigin { Unstated, Local, Prefab, Default, Unknown };

  /// @brief Tooltip of a field's name: what it does, its name and type, then where its value comes from.
  /// @param type Component.
  /// @param field Field of the component.
  /// @param origin Source of the value; Unstated leaves the last line out.
  /// @param prefab Key of the prefab, for FieldOrigin::Prefab.
  void field_tooltip(const sdk::ComponentInfo &type, const sdk::FieldInfo &field,
                     FieldOrigin origin = FieldOrigin::Unstated, const char *prefab = "");

  /// @brief A field that names a project file, chosen from the files of the right type.
  struct AssetField {
    /// @brief Component and field the picker belongs to.
    const char *component, *field;
    /// @brief Label of the blank choice.
    const char *blank;
    /// @brief File name endings to list; null for unused entries.
    std::array<const char *, 3> suffixes;
  };

  /// @brief Finds the file picker of a field.
  /// @param type Component.
  /// @param field Field of the component.
  /// @return The picker's description, or null when the field does not name a file with a picker here.
  const AssetField *asset_field(const sdk::ComponentInfo &type, const sdk::FieldInfo &field);

  /// @brief Combo box of the project files an asset field can name.
  /// @param documents Lists the project's files.
  /// @param asset Picker description.
  /// @param value Field value text.
  /// @param trailing_width Width to leave free after the box.
  /// @return The chosen path on the frame the user picks one; empty for the blank entry.
  std::optional<std::string> pick_asset(Documents &documents, const AssetField &asset, const char *value, float trailing_width = 0.0f);

  /// @brief The scene and arrival fields of a Door component, which use pickers instead of text boxes.
  struct DoorFields {
    /// @param type Component; any type other than Door has no door fields.
    explicit DoorFields(const sdk::ComponentInfo &type) {
      if(std::string_view(type.name) != "Door") return;
      scene = sdk::find_field(type, "scene");
      if(scene && !sdk::text_field_size(scene->type)) scene = nullptr;
      arrival = typed_field(type, "arrival", sdk::FieldType::String);
    }
    /// @brief Reports whether a field is Door.scene or Door.arrival.
    /// @param field Field of the component.
    /// @return True for a door field.
    bool has(const sdk::FieldInfo &field) const { return scene == &field || arrival == &field; }
    /// @brief Capacity of Door.scene.
    /// @return Bytes including the terminator; 0 without a scene field.
    int scene_capacity() const { return scene ? sdk::text_field_size(scene->type) : 0; }
    /// @brief The scene and arrival fields; null when missing.
    const sdk::FieldInfo *scene = nullptr, *arrival = nullptr;
  };

  /// @brief Reports whether a field is BoxCollider2D.category.
  /// @param type Component.
  /// @param field Field of the component.
  /// @return True for the category field.
  bool is_collision_category(const sdk::ComponentInfo &type, const sdk::FieldInfo &field);

  /// @brief The project's name for a collision category.
  /// @param labels Category names by number; empty for unnamed.
  /// @param value Field value text.
  /// @return The name, or null when the category is unnamed or the value is not a category.
  const char *collision_category_label(const std::vector<std::string> &labels, const char *value);

  /// @brief Combo box of the named collision categories.
  /// @param labels Category names by number; empty for unnamed.
  /// @param value Field value text.
  /// @param trailing_width Width to leave free after the box.
  /// @return The chosen category on the frame the user picks one; nothing when no category is named.
  std::optional<uint32_t> pick_collision_category(const std::vector<std::string> &labels,const char *value,float trailing_width=0.0f);

  /// @brief Reports whether a field holds one bit per collision category, such as BoxCollider2D.mask.
  /// @param type Component.
  /// @param field Field of the component.
  /// @return True for the mask field.
  bool is_collision_mask(const sdk::ComponentInfo &type, const sdk::FieldInfo &field);

  /// @brief Checkboxes for the category bits of a collision mask, with All and None.
  /// @param labels Category names by number; empty for unnamed.
  /// @param value Field value text.
  /// @return The new mask on the frame the user changes it.
  std::optional<uint32_t> pick_collision_mask(const std::vector<std::string> &labels, const char *value);

  /// @brief The picker a Sprite component field uses.
  enum class SpriteField { Other, Asset, Clip };

  /// @brief Classifies a field as Sprite.asset, Sprite.clip or another field.
  /// @param type Component.
  /// @param field Field of the component.
  /// @return The kind of picker the field uses.
  SpriteField sprite_field(const sdk::ComponentInfo &type, const sdk::FieldInfo &field);

  /// @brief Combo box of strings with a blank entry, drawing names literally.
  /// @param blank Label of the blank entry.
  /// @param value Field value text.
  /// @param options Called with a function that lists one option.
  /// @param capacity Field capacity in bytes; longer options are omitted. 0 for no limit.
  /// @param trailing_width Width to leave free after the box.
  /// @return The chosen value on the frame the user picks one; empty for the blank entry.
  template<class Options> std::optional<std::string_view> pick_string(const char *blank,const char *value,
    Options options,int capacity=0,float trailing_width=0.0f) {
    std::optional<std::string_view> selection;
    ImGui::SetNextItemWidth(std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width));
    if(begin_value_combo("##reference value", *value ? value : blank)) {
      if(ImGui::Selectable(blank, !*value)) selection = "";
      if(!*value) ImGui::SetItemDefaultFocus();
      bool too_long = false;
      const auto option = [&](const std::string &name) {
        if(capacity && name.size() >= static_cast<size_t>(capacity)) { too_long = true; return; }
        ImGui::PushID(name.data(), name.data() + name.size());
        const bool selected = name == value;
        if(literal_selectable("##option", name.c_str(), selected)) selection = name;
        item_tooltip("%s", name.c_str());
        if(selected) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      };
      options(option);
      if(too_long) ImGui::TextDisabled("Entries over %d UTF-8 bytes are omitted.", capacity - 1);
      ImGui::EndCombo();
    }
    return selection;
  }

  /// @brief Combo box of sprite descriptors, or of one descriptor's clips.
  /// @param documents Lists the project's sprite descriptors.
  /// @param field Asset or Clip.
  /// @param value Field value text.
  /// @param descriptor Descriptor whose clips are listed; null when it is unknown or invalid.
  /// @param trailing_width Width to leave free after the box.
  /// @return The chosen value on the frame the user picks one.
  std::optional<std::string_view> pick_sprite(Documents &documents,SpriteField field,const char *value,
    const sdk::SpriteClips *descriptor,float trailing_width=0.0f);

  /// @brief Combo box of the entities placed in a scene, for a FieldType::Entity field.
  /// @param scene The scene.
  /// @param label ImGui label; text before "##" is shown.
  /// @param value Field value text.
  /// @param exclude Entity not offered, such as the field's own entity; sdk::scene_end for none.
  /// @param trailing_width Width to leave free after the box.
  /// @param require_component Component id a candidate must have to be offered, such as the Zone3D id of
  /// this document for a Portal3D endpoint; UINT16_MAX offers any placed entity.
  /// @return The new reference text on the frame the user picks a different one.
  std::optional<std::string> pick_entity_reference(const sdk::SceneDocument &scene,const char *label,const char *value,
    uint32_t exclude,float trailing_width,uint16_t require_component=UINT16_MAX);

  /// @brief Explains a Sprite.clip value: a missing clip, or what a blank value uses.
  /// @param value Field value text.
  /// @param descriptor The effective sprite descriptor; null when it is unknown or invalid.
  void describe_clip(const char *value, const sdk::SpriteClips *descriptor);
}
