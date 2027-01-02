#include "scene_field_widgets.hpp"
#include "builtin_defaults.hpp"
#include "component_help.hpp"
#include "documents.hpp"
#include "entity_reference.hpp"
#include "scene_metadata.hpp"

#include <cstdio>

namespace editor {
  std::optional<uint32_t> pick_field_choice(const sdk::FieldInfo &field, const char *value, const char *label) {
    uint32_t current = 0;
    const bool known = sdk::parse_value(sdk::FieldType::UInt32, value, &current);
    const auto *choice = known ? scene_field_choice(field, current) : nullptr;
    std::optional<uint32_t> selected;
    if(ImGui::BeginCombo(label, nullptr, ImGuiComboFlags_CustomPreview)) {
      for(uint8_t i = 0; i < field.choice_count; ++i) {
        const auto &entry = field.choices[i];
        ImGui::PushID(i);
        const bool active = known && current == entry.value;
        if(literal_selectable("##value", entry.name, active)) selected = entry.value;
        if(active) ImGui::SetItemDefaultFocus();
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    if(ImGui::BeginComboPreview()) {
      ImGui::TextUnformatted(choice ? choice->name : known ? value : "Choose value");
      ImGui::EndComboPreview();
    }
    return selected;
  }

  const std::string *exported_default(const nlohmann::json &registry, const char *type, const char *field) {
    const auto defaults = registry.find("defaults");
    if(defaults == registry.end()) return nullptr;
    const auto component = defaults->find(type);
    if(component == defaults->end()) return nullptr;
    const auto value = component->find(field);
    return value == component->end() ? nullptr : value->get_ptr<const std::string *>();
  }

  const sdk::FieldInfo *typed_field(const sdk::ComponentInfo &type, const char *name, sdk::FieldType kind) {
    const auto *field = sdk::find_field(type, name);
    return field && field->type == kind ? field : nullptr;
  }

  const char *field_default(const nlohmann::json &registry, const sdk::ComponentInfo &type,
                            const sdk::FieldInfo &field, char (&buffer)[sdk::max_value_text]) {
    if(const auto *value = exported_default(registry, type.name, field.name)) return value->c_str();
    const auto *native = sdk::find_component(type.name);
    const auto *native_field = native ? sdk::find_field(*native, field.name) : nullptr;
    const auto *bytes = native ? static_cast<const char *>(sdk::builtin_component_defaults(*native)) : nullptr;
    if(bytes && native_field && native_field->type == field.type &&
       sdk::format_value(field.type, bytes + native_field->offset, buffer, sizeof(buffer)) >= 0) return buffer;
    // An Entity default is always null: no live entity exists when a component's defaults are compiled.
    return field.type == sdk::FieldType::Entity ? null_entity_reference.data() : nullptr;
  }

  std::array<uint8_t, sdk::max_component_fields> field_order(const sdk::ComponentInfo &type) {
    std::array<uint8_t, sdk::max_component_fields> order{};
    std::array<bool, sdk::max_component_fields> placed{};
    uint8_t count = 0;
    const auto place = [&](uint8_t field) { order[count++] = field; placed[field] = true; };
    if(const auto *native = sdk::find_component(type.name))
      for(uint8_t i = 0; i < native->field_count; ++i)
        if(const auto *field = sdk::find_field(type, native->fields[i].name)) place(static_cast<uint8_t>(field - type.fields));
    for(uint8_t i = 0; i < type.field_count; ++i) if(!placed[i]) place(i);
    return order;
  }

  void field_tooltip(const sdk::ComponentInfo &type, const sdk::FieldInfo &field, FieldOrigin origin, const char *prefab) {
    static constexpr const char *origins[] = {"", "\nSet here", "\nFrom the prefab ", "\nDefault value", "\nDefault value not known"};
    const char *help = field_help(type.name, field.name);
    item_tooltip("%s%s%s · %s%s%s", help ? help : "", help ? "\n" : "", field.name, sdk::field_type_name(field.type),
                 origins[static_cast<size_t>(origin)], origin == FieldOrigin::Prefab ? prefab : "");
  }

  const AssetField *asset_field(const sdk::ComponentInfo &type, const sdk::FieldInfo &field) {
    static constexpr AssetField assets[] = {
      {"ScreenUi", "asset", "No UI layout", {".ui.json"}},
      {"ParticleEmitter2D", "asset", "No effect", {".vfx.json"}},
      {"Vfx2D", "asset", "No effect", {".vfx.json"}},
      {"Vfx3D", "asset", "No effect", {".vfx3d.json"}},
      {"Lod3D", "mesh_1", "Keep the full mesh", {".mesh.json"}},
      {"Lod3D", "mesh_2", "Keep mesh_1", {".mesh.json"}},
      {"Decal3D", "texture", "No image", {".png", ".jpg", ".jpeg"}},
      {"MeshRenderer3D", "reflection_picture", "No picture", {".png", ".jpg", ".jpeg"}},
      {"Sky3D", "picture", "No picture", {".png", ".jpg", ".jpeg"}},
      {"Sky3D", "cloud_picture", "Built-in shape", {".png", ".jpg", ".jpeg"}},
      {"AudioEmitter3D", "clip", "No sound", {".wav"}},
      {"Animator3D", "skeleton", "No skeleton", {".skel.json"}},
      {"Animator3D", "animations", "No animations", {".anim3d.json"}},
      {"Collider3D", "convex_mesh", "No convex mesh", {".mesh.json"}},
    };
    for(const auto &asset : assets)
      if(std::string_view(type.name) == asset.component && std::string_view(field.name) == asset.field) return &asset;
    return nullptr;
  }

  std::optional<std::string> pick_asset(Documents &documents, const AssetField &asset, const char *value, float trailing_width) {
    std::vector<std::string> paths;
    const auto chosen = pick_string(asset.blank, value, [&](const auto &option) {
      if(ImGui::IsWindowAppearing()) documents.refresh_files();
      std::vector<std::string_view> suffixes;
      for(const char *suffix : asset.suffixes) if(suffix) suffixes.emplace_back(suffix);
      paths = documents.files_ending(suffixes);
      for(const auto &path : paths) option(path);
      if(paths.empty()) ImGui::TextDisabled("No %s files in this project.", asset.suffixes[0]);
    }, sdk::path_field_size, trailing_width);
    if(!chosen) return std::nullopt;
    return std::string(*chosen);
  }

  bool is_collision_category(const sdk::ComponentInfo &type, const sdk::FieldInfo &field) {
    // One category vocabulary for 2D and 3D: BoxCollider2D and Collider3D both name a project
    // category 0..31, so both get the named-category picker from the project's collision_categories.
    const auto name=std::string_view(type.name);
    const bool owner=name=="BoxCollider2D"||name=="Collider3D";
    return owner&&std::string_view(field.name)=="category"&&field.type==sdk::FieldType::UInt32;
  }

  const char *collision_category_label(const std::vector<std::string> &labels, const char *value) {
    uint32_t index;
    if(!sdk::parse_value(sdk::FieldType::UInt32, value, &index) || index >= labels.size() || labels[index].empty())
      return nullptr;
    return labels[index].c_str();
  }

  std::optional<uint32_t> pick_collision_category(const std::vector<std::string> &labels,const char *value,float trailing_width) {
    if(std::none_of(labels.begin(),labels.end(),[](const auto &label) {return !label.empty();})) return {};
    const auto *label=collision_category_label(labels,value);
    std::optional<uint32_t> selected;
    ImGui::SetNextItemWidth(std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width));
    if(ImGui::BeginCombo("##category",label?label:"Choose named category")) {
      for(uint32_t i = 0; i < labels.size(); ++i) {
        if(labels[i].empty()) continue;
        ImGui::PushID(static_cast<int>(i));
        if(ImGui::Selectable(labels[i].c_str(), label == labels[i].c_str())) selected = i;
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }
    return selected;
  }

  bool is_collision_mask(const sdk::ComponentInfo &type, const sdk::FieldInfo &field) {
    // The bit-per-category mask, for every component that carries one: BoxCollider2D::mask and
    // Collider3D::mask, plus the masks that steer the 3D queries - the collision_mask of a character,
    // a trigger volume, a ragdoll and a round shadow.
    const auto name=std::string_view(type.name);
    const auto field_name=std::string_view(field.name);
    if(field.type!=sdk::FieldType::UInt32) return false;
    if(name=="BoxCollider2D"&&field_name=="mask") return true;
    if(name=="Collider3D"&&field_name=="mask") return true;
    if(name=="CharacterController3D"&&field_name=="collision_mask") return true;
    return (name=="TriggerVolume3D"||name=="Ragdoll3D"||name=="RoundShadow3D")&&field_name=="collision_mask";
  }

  // One checkbox per category bit: named categories first (their number when unnamed), the remaining bits
  // folded away, then All and None. Uses the same labels as pick_collision_category.
  std::optional<uint32_t> pick_collision_mask(const std::vector<std::string> &labels, const char *value) {
    uint32_t mask = UINT32_MAX;
    sdk::parse_value(sdk::FieldType::UInt32, value, &mask);
    std::optional<uint32_t> chosen;
    const auto &style = ImGui::GetStyle();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    const auto checkboxes = [&](uint32_t first, uint32_t end) {
      for(uint32_t i = first; i < end; ++i) {
        char number[4];
        std::snprintf(number, sizeof(number), "%u", i);
        const char *label = i < labels.size() && !labels[i].empty() ? labels[i].c_str() : number;
        const float width = ImGui::GetFrameHeight() + style.ItemInnerSpacing.x + ImGui::CalcTextSize(label, nullptr, true).x;
        if(i > first && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right) ImGui::SameLine();
        ImGui::PushID(static_cast<int>(i));
        bool detected = mask & (uint32_t{1} << i);
        if(ImGui::Checkbox(label, &detected)) chosen = detected ? mask | (uint32_t{1} << i) : mask & ~(uint32_t{1} << i);
        item_tooltip("Detect category %u.", i);
        ImGui::PopID();
      }
    };
    const auto named = static_cast<uint32_t>(std::min<size_t>(labels.size(), 32));
    checkboxes(0, named);
    if(named < 32 && ImGui::TreeNode("##other categories", named ? "Categories %u-31" : "Categories 0-31", named)) {
      checkboxes(named, 32);
      ImGui::TreePop();
    }
    if(compact_button("All")) chosen = UINT32_MAX;
    item_tooltip("Detect every category.");
    ImGui::SameLine();
    if(compact_button("None")) chosen = 0;
    item_tooltip("Detect no category.");
    return chosen;
  }

  SpriteField sprite_field(const sdk::ComponentInfo &type, const sdk::FieldInfo &field) {
    if(std::string_view(type.name) != "Sprite") return SpriteField::Other;
    if(field.type == sdk::FieldType::Path && std::string_view(field.name) == "asset") return SpriteField::Asset;
    if(field.type == sdk::FieldType::String && std::string_view(field.name) == "clip") return SpriteField::Clip;
    return SpriteField::Other;
  }

  std::optional<std::string_view> pick_sprite(Documents &documents,SpriteField field,const char *value,
    const sdk::SpriteClips *descriptor,float trailing_width) {
    const bool asset = field == SpriteField::Asset;
    const char *blank = asset ? "No sprite asset (blank value)" : "Use descriptor default (blank)";
    return pick_string(blank, value, [&](const auto &option) {
      if(asset) {
        if(ImGui::IsWindowAppearing()) documents.refresh_files();
        for(const auto &name : documents.sprite_stems()) option(name);
        if(documents.sprite_stems().empty()) ImGui::TextDisabled("No .sprite.json descriptors found.");
      } else if(descriptor) {
        for(const auto &entry : descriptor->clips) option(entry.first);
      } else ImGui::TextDisabled("Choose a valid sprite descriptor to list clips.");
    },asset?sdk::path_field_size:sdk::string_field_size,trailing_width);
  }

  // The one picker for every FieldType::Entity field: None, then each placed entity in the document. A value naming
  // no placed entity stays visible as missing until replaced or cleared. Returns scene text only when it changes.
  std::optional<std::string> pick_entity_reference(const sdk::SceneDocument &scene,const char *label,const char *value,
    uint32_t exclude,float trailing_width,uint16_t require_component) {
    const auto current=resolve_entity_reference(scene,value);
    using State=EntityReference::State;
    std::optional<std::string> selection;
    const float label_width=ImGui::CalcTextSize(label,nullptr,true).x;
    ImGui::SetNextItemWidth(std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width-
      (label_width>0.0f?label_width+ImGui::GetStyle().ItemInnerSpacing.x:0.0f)));
    if(ImGui::BeginCombo(label,nullptr,ImGuiComboFlags_CustomPreview)) {
      if(ImGui::Selectable("None",current.state==State::None) && current.state!=State::None)
        selection=std::string(null_entity_reference);
      if(current.state==State::None) ImGui::SetItemDefaultFocus();
      unsigned offered=0;
      for(uint32_t p=0;p<scene.objects().size();++p) {
        // A Portal3D or ZoneMember3D reference must name a room, so only room entities are
        // offered; naming anything else fails the load, and offering it would be a trap.
        if(!entity_reference_candidate(scene,p,exclude,require_component)) continue;
        ++offered;
        const auto &candidate=scene.objects()[p];
        const auto reference=entity_reference_value(candidate.key);
        const bool selected=current.object==p;
        ImGui::PushID(static_cast<int>(p));
        if(literal_selectable("##entity",reference.c_str(),selected) && !selected) selection=reference;
        if(selected) ImGui::SetItemDefaultFocus();
        item_tooltip("%s · %s",*candidate.name?candidate.name:candidate.key,scene.sources()[candidate.source].path);
        ImGui::PopID();
      }
      if(!offered && require_component!=UINT16_MAX)
        ImGui::TextDisabled("No entity here has the component this field needs.");
      ImGui::EndCombo();
    }
    if(ImGui::BeginComboPreview()) {
      if(current.state==State::None) ImGui::TextUnformatted("None");
      else if(current.state==State::Placed) ImGui::TextUnformatted(value);
      else ImGui::Text("%s (missing)",value);
      ImGui::EndComboPreview();
    }
    return selection;
  }

  void describe_clip(const char *value, const sdk::SpriteClips *descriptor) {
    if(!descriptor) {
      if(*value) ImGui::TextWrapped("Cannot resolve this clip without a valid sprite descriptor.");
    } else if(*value) {
      if(descriptor->clips.find(value) == descriptor->clips.end())
        ImGui::TextWrapped("Clip not found in the effective sprite descriptor.");
    } else if(descriptor->clips.empty()) ImGui::TextDisabled("Blank uses cell 0.");
    else {
      const auto &name = descriptor->clips.begin()->first;
      if(name.size() < sdk::string_field_size) ImGui::TextDisabled("Blank uses the first clip: %s", name.c_str());
      else ImGui::TextDisabled("Blank uses the first clip in the descriptor.");
    }
  }
}
