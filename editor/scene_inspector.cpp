#include "scene_preview_internal.hpp"
#include "scene_field_widgets.hpp"
#include "asset_path_ui.hpp"
#include "builtin_defaults.hpp"
#include "component_help.hpp"
#include "component_setup.hpp"
#include "documents.hpp"
#include "entity_reference.hpp"
#include "numeric_field.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <tuple>

namespace editor {
#ifndef __EMSCRIPTEN__
  namespace {
    // What to call the swatch for the colour whose red channel this field is; null for any other field.
    const char *color_field(std::string_view component,std::string_view red) {
      static constexpr struct { std::string_view component,red; const char *label; } colors[]={
        {"","r","Color"},{"","tint_r","Color"},{"","end_r","End color"},
        {"Sky3D","sky_r","Sky tint"},{"Sky3D","horizon_r","Horizon tint"},{"Sky3D","cloud_r","Cloud tint"},{"Sky3D","cloud_shade_r","Cloud shade"},{"Sky3D","ground_r","Ground tint"},
      };
      for(const auto &color:colors)
        if(red==color.red && (color.component.empty() || component==color.component)) return color.label;
      return nullptr;
    }
  }
#endif
  bool ScenePreview::edit_scene_field(uint32_t object,uint16_t component,uint8_t member,const std::string_view *value) {
    // A caller may be pinning a value borrowed from the document being edited.
    const std::string owned=value?std::string(*value):std::string{};
    const std::string_view text=owned;const auto *input=value?&text:nullptr;
    bool ok=false;
#ifndef __EMSCRIPTEN__
    const auto *type=scene_.type(component);const std::string_view name=type?type->name:"";
    if(three_d_context_ && three_d() && type && member<type->field_count && name=="Parent3D" &&
       std::string_view(type->fields[member].name)=="parent") {
      uint32_t parent=sdk::scene_end;
      if(input) {
        const auto target=resolve_entity_reference(scene_,text);
        if(target.state==EntityReference::State::Missing) {notice_="Parent3D target is not a placed entity in this scene.";return false;}
        parent=target.object;
      }
      ok=reparent_entity(object,parent,input==nullptr);
    } else if(three_d_context_ && name.size()>=2 && name.substr(name.size()-2)=="3D")
      ok=input?commit_three_d(object,name,{{type->fields[member].name,owned}}):reset_three_d(object,component,member);
    else
#endif
      ok=edit([&](auto &error) {return scene_.edit_field(object,component,member,input,error);});
    if(ok) {
      const auto found=inline_fields_.find({object,component,member});
      if(found!=inline_fields_.end()) {
        if(input) found->second.value=found->second.original=owned;
        else found->second.value=found->second.original;
        found->second.error.clear();
      }
    }
    return ok;
  }

  size_t ScenePreview::pending_fields() const {
    size_t count=0;
    for(const auto &[id,field]:inline_fields_) if(field.pending()) ++count;
    return count;
  }

  bool ScenePreview::apply_fields() {
    for(auto &[id,field]:inline_fields_) {
      if(!field.pending()) continue;
      const auto [object,component,member]=id;
      if(object>=scene_.objects().size() || field.key!=scene_.objects()[object].key) {
        notice_="Field target changed. Discard its edits before continuing.";return false;
      }
      std::string normalized;std::string_view text=field.value;
      const auto *type=scene_.type(component);
      if(type && member<type->field_count && !type->fields[member].choice_count) {
        const auto field_type=type->fields[member].type;
        if(field_type==sdk::FieldType::Float || field_type==sdk::FieldType::Int32 || field_type==sdk::FieldType::UInt32) {
          if(!normalize_numeric_expression(field_type,field.value,normalized)) {
            field.error="Invalid numeric value or expression for this field.";return false;
          }
          text=normalized;
        }
      }
      if(!edit_scene_field(object,component,member,&text)) {
        field.error=notice_;return false;
      }
      field.value=field.original=text;field.error.clear();
    }
    return true;
  }

  bool ScenePreview::draw_add_component(const fs::path &root, Documents &documents, uint32_t index,
                                        const sdk::ComponentInfo *chosen) {
    if(chosen) {
      add_component_type_ = chosen->id;
      const auto *builtin = sdk::find_component(chosen->name);
      const auto *bytes = builtin ? static_cast<const char *>(sdk::builtin_component_defaults(*builtin)) : nullptr;
      for(uint8_t i = 0; i < chosen->field_count; ++i) {
        const auto &field = chosen->fields[i];
        auto &draft = initial_fields_[i];
        draft = {};
        if(const auto *text = exported_default(registry_, chosen->name, field.name)) draft.default_value = *text;
        if(!draft.default_value && bytes) {
          const auto *native_field = sdk::find_field(*builtin, field.name);
          char value[sdk::max_value_text];
          if(native_field && native_field->type == field.type &&
             sdk::format_value(field.type, bytes + native_field->offset, value, sizeof(value)) >= 0)
            draft.default_value = value;
        }
        if(draft.default_value) draft.value = *draft.default_value;
      }
      notice_.clear();
      ImGui::OpenPopup("Add prefab component");
    }
    // Stay centred and within the window as fields are ticked; the field list scrolls instead.
    ImVec2 max_size(0, 0);
    if(ImGui::IsPopupOpen("Add prefab component")) max_size = center_creation_popup(38.0f, ImGuiCond_Always);
    if(!ImGui::BeginPopup("Add prefab component")) return false;
    const auto *type = scene_.type(add_component_type_);
    if(!type) {
      ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
      return false;
    }
    ImGui::Text("Add %s", type->name);
    if(const char *help = component_help(type->name)) wrapped_hint("%s", help);
    if(type->field_count) ImGui::TextDisabled("Check a field to set an initial override.");
    const auto *sprite_asset = std::string_view(type->name) == "Sprite" ? typed_field(*type, "asset", sdk::FieldType::Path) : nullptr;
    const DoorFields door(*type);
    const auto order = field_order(*type);
    begin_popup_list("Initial fields", max_size, notice_.empty() ? 0 : 3);
    for(uint8_t position = 0; position < type->field_count; ++position) {
      const auto i = order[position];
      const auto &field = type->fields[i];
      auto &draft = initial_fields_[i];
      ImGui::PushID(i);
      ImGui::Checkbox(field.name, &draft.enabled);
      field_tooltip(*type, field);
      ImGui::SameLine();
      if(draft.default_value) {
        const auto &value = *draft.default_value;
        ImGui::TextDisabled("(%s, default: %s)", sdk::field_type_name(field.type), value.empty() ? "\"\"" : value.c_str());
      } else ImGui::TextDisabled("(%s, default unavailable)", sdk::field_type_name(field.type));
      if(draft.enabled) {
        ImGui::Indent();
        const auto picker = sprite_field(*type, field);
        const auto *asset = asset_field(*type, field);
        if(asset) {
          if(auto value = pick_asset(documents, *asset, draft.value.c_str())) draft.value = std::move(*value);
        } else if(picker != SpriteField::Other) {
          const SpritePreview *sprite = nullptr;
          if(sprite_asset) {
            const auto &chosen_asset = initial_fields_[sprite_asset - type->fields];
            const auto *stem = chosen_asset.enabled ? &chosen_asset.value : chosen_asset.default_value ? &*chosen_asset.default_value : nullptr;
            if(stem && stem->size() < sdk::path_field_size && sdk::valid_project_relative_path(*stem))
              sprite = &sprite_descriptor(root, *stem, true);
          }
          const auto *descriptor = sprite && !sprite->descriptor_error ? &sprite->descriptor : nullptr;
          if(picker == SpriteField::Clip) describe_clip(draft.value.c_str(), descriptor);
          else if(sprite && sprite->descriptor_error) ImGui::TextWrapped("%s", sprite->descriptor_error);
          if(const auto value = pick_sprite(documents, picker, draft.value.c_str(), descriptor)) draft.value.assign(*value);
        } else if(door.has(field)) {
          const char *scene = "";
          if(door.scene) {
            const auto &target = initial_fields_[door.scene - type->fields];
            if(target.enabled) scene = target.value.c_str();
            else if(target.default_value) scene = target.default_value->c_str();
          }
          if(const auto value = draw_door_field(root, documents, &field == door.scene, draft.value.c_str(),
                                               scene, door.scene_capacity()))
            draft.value.assign(*value);
          describe_door_field(root, &field == door.scene, draft.value.c_str(), scene, door.scene_capacity());
        } else if(is_collision_category(*type, field)) {
          if(const auto choice = pick_collision_category(collision_categories_, draft.value.c_str()))
            draft.value = std::to_string(*choice);
        } else if(is_collision_mask(*type, field)) {
          if(const auto chosen = pick_collision_mask(collision_categories_, draft.value.c_str()))
            draft.value = std::to_string(*chosen);
        }
        if(field.choice_count) {
          if(const auto choice = pick_field_choice(field, draft.value.c_str())) draft.value = std::to_string(*choice);
        } else if(field.type == sdk::FieldType::Bool) {
          bool checked = false;
          if(draft.value.empty()) draft.value = "false";
          sdk::parse_value(field.type, draft.value.c_str(), &checked);
          if(ImGui::Checkbox("##initial value", &checked)) draft.value = checked ? "true" : "false";
        } else if(!asset && picker == SpriteField::Other && !door.has(field) && !is_collision_mask(*type, field)) {
          ImGui::SetNextItemWidth(ImGui::GetFontSize() * 15);
          ImGui::InputText("##initial value", &draft.value);
        }
        ImGui::Unindent();
      }
      ImGui::PopID();
    }
    ImGui::EndChild();
    const bool attempted = ImGui::Button("Add");
    if(attempted) {
      const char *failed_field = nullptr;
      const bool ok = edit([&](auto &error) {
        if(!scene_.edit_component(index, type->id, true, error)) return false;
        for(uint8_t i = 0; i < type->field_count; ++i) {
          const auto &draft = initial_fields_[i];
          if(!draft.enabled) continue;
          const std::string_view text = draft.value;
          if(!scene_.edit_field(index, type->id, i, &text, error)) {
            failed_field = type->fields[i].name;
            return false;
          }
        }
        return true;
      });
      if(ok) {reveal_component_object_=index;reveal_component_=type->id;ImGui::CloseCurrentPopup();}
      else if(failed_field) notice_ = std::string(failed_field) + ": " + notice_;
    }
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) {
      notice_.clear();
      ImGui::CloseCurrentPopup();
    }
    if(!notice_.empty()) ImGui::TextWrapped("%s", notice_.c_str());
    ImGui::EndPopup();
    // A failed transaction can also invalidate the inspector's scene references.
    return attempted;
  }

  // Says what an unfinished component still needs, with a button when that is another component. Returns true after an
  // edit, which invalidates the inspector's scene references.
  bool ScenePreview::draw_component_need(uint32_t index, const char *component) {
    const auto need = component_need(scene_, index, component);
    if(!need) return false;
    ImGui::PushStyleColor(ImGuiCol_Text, warning_text_color());
    ImGui::TextWrapped("%s", need->message.c_str());
    ImGui::PopStyleColor();
    if(!need->component || !writable_ || scene_.objects()[index].source != 0) return false;
    if(!compact_button((std::string("Add ") + need->component).c_str())) return false;
    const auto id = scene_.type_id(need->component);
    if(edit([&](auto &error) { return scene_.edit_component(index, id, true, error); })) {
      reveal_component_object_ = index;
      reveal_component_ = id;
    }
    return true;
  }

  // The Add Component list: the game's own components, then the ones for this kind of scene, then the other kind.
  const sdk::ComponentInfo *ScenePreview::pick_new_component(const ObjectComponents &inherited, const ObjectComponents &authored) {
    if(!ImGui::BeginCombo("##add component", "Add Component", ImGuiComboFlags_HeightLarge)) return nullptr;
    if(ImGui::IsWindowAppearing()) {
      component_filter_.clear();
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    const bool enter = ImGui::InputTextWithHint("##component filter", "Filter, such as light or sound", &component_filter_,
                                                ImGuiInputTextFlags_EnterReturnsTrue);
    struct Entry { int group; size_t rank; const sdk::ComponentInfo *type; };
    std::vector<Entry> entries;
    for(uint16_t id = 0; id < type_count_; ++id) {
      const auto *type = scene_.type(id);
      const std::string_view name = type->name;
      if(inherited[id] || authored[id] || name == "Name") continue;
      // Effect files do everything it does; it stays for scenes that have it.
      if(name == "ParticleEmitter3D") continue;
      const char *help = component_help(name);
      if(!matches_filter(name, component_filter_) && !(help && matches_filter(help, component_filter_))) continue;
      const bool for_3d = name == "ScreenUi" ? three_d() : name.size() > 2 && name.substr(name.size() - 2) == "3D";
      entries.push_back({!help ? 0 : for_3d == three_d() ? 1 : 2, component_rank(name), type});
    }
    std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
      return std::tie(a.group, a.rank, a.type->id) < std::tie(b.group, b.rank, b.type->id);
    });
    const sdk::ComponentInfo *chosen = nullptr;
    int group = -1;
    for(const auto &entry : entries) {
      if(group != entry.group) {
        group = entry.group;
        ImGui::SeparatorText(group == 0 ? "This game" : (group == 1) == three_d() ? "3D" : "2D");
      }
      if(ImGui::Selectable(entry.type->name)) chosen = entry.type;
      if(const char *help = component_help(entry.type->name)) item_tooltip("%s", help);
    }
    if(entries.empty()) ImGui::TextDisabled("No component matches.");
    if(enter && !component_filter_.empty() && !entries.empty()) {
      // A name match beats one found only in a description.
      const auto named = std::find_if(entries.begin(), entries.end(), [&](const Entry &entry) { return matches_filter(entry.type->name, component_filter_); });
      chosen = (named == entries.end() ? entries.front() : *named).type;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndCombo();
    return chosen;
  }

  void ScenePreview::draw_object(const fs::path &root, Documents &documents, uint32_t index) {
    const auto &entity = scene_.objects()[index];
    const auto remember_inspector_scroll=[&](float y) {
      inspector_scroll_key_=entity.key;inspector_scroll_prefab_=entity.prefab;inspector_scroll_y_=y;inspector_scroll_pending_=true;
    };
    const auto defer_field_edit=[&](uint16_t component,uint8_t member,const std::string_view *value,bool reset=false) {
      if(deferred_field_edit_ && !(reset && deferred_field_edit_->object==index &&
          deferred_field_edit_->component==component && deferred_field_edit_->field==member)) return false;
      deferred_field_edit_=DeferredFieldEdit{index,component,member,value?std::string(*value):std::string{},reset,ImGui::GetScrollY()};
      return true;
    };
    const bool editable = writable_ && entity.source == 0;
    ObjectComponents inherited{}, authored{};
    const auto collect = [&](const sdk::SceneObject &object, auto &components) {
      for(auto i = object.first_component; i != sdk::scene_end; i = scene_.component(i).next) {
        const auto &component = scene_.component(i);
        components[component.type] = &component;
      }
    };
    if(const auto *base = prefab_for(entity)) {
      collect(*base, inherited);
      ImGui::TextDisabled("Prefab: %s", entity.base);
    }
    collect(entity, authored);
    const sdk::ComponentInfo *chosen = editable ? pick_new_component(inherited, authored) : nullptr;
    if(editable && entity.prefab) {
      if(draw_add_component(root, documents, index, chosen)) {
        if(reveal_component_object_!=index) remember_inspector_scroll(ImGui::GetScrollY());
        return;
      }
    } else if(chosen) {
      const bool added=edit([&](auto &error) {return scene_.edit_component(index,chosen->id,true,error);});
      if(added) {reveal_component_object_=index;reveal_component_=chosen->id;}
      else remember_inspector_scroll(ImGui::GetScrollY());
      return;
    }
    // Transforms first, then related components together, whatever order the registry lists them in.
    std::vector<std::pair<size_t,uint16_t>> shown;
    for(uint16_t id=0;id<type_count_;++id) if(inherited[id] || authored[id]) shown.emplace_back(component_rank(scene_.type(id)->name),id);
    std::sort(shown.begin(),shown.end());
    for(const auto &entry:shown) {
      const uint16_t id=entry.second;
      const auto *type = scene_.type(id);
      const std::string_view type_name=type->name;
#ifndef __EMSCRIPTEN__
      const bool native_editor=three_d_context_&&
        (type_name=="Transform3D"||type_name=="MeshRenderer3D"||type_name=="Camera3D"||type_name=="Light3D"||type_name=="Motion3D"||type_name=="Ragdoll3D"||type_name=="Sky3D"||type_name=="Sprite3D"||type_name=="Ui3D");
      if(native_editor) draw_three_d_inspector(root,index);
#endif
      ImGui::PushID(id);
      size_t local_count=0;
      if(authored[id]) for(auto f=authored[id]->first_field;f!=sdk::scene_end;f=scene_.field(f).next) ++local_count;
      bool pending=false;
#ifndef __EMSCRIPTEN__
      pending=component_pending(index,type->name);
#endif
      for(auto field=inline_fields_.lower_bound({index,id,0});field!=inline_fields_.end() && std::get<0>(field->first)==index && std::get<1>(field->first)==id;++field) pending|=field->second.pending();
      const bool reveal_component=reveal_component_object_==index && reveal_component_==id;
      const bool auto_expand=type_name=="Transform3D" || type_name=="Transform2D" ||
        type_name=="MeshRenderer3D" || type_name=="Sprite" || type_name=="Sprite3D" ||
        type_name=="Camera2D" || type_name=="Camera3D" || type_name=="Light3D";
      if(reveal_component) ImGui::SetNextItemOpen(true,ImGuiCond_Always);
      else if(component_disclosure_) ImGui::SetNextItemOpen(component_disclosure_>0,ImGuiCond_Always);
      else if(auto_expand) ImGui::SetNextItemOpen(true,ImGuiCond_Once);
      char header[160];
      std::snprintf(header,sizeof(header),"%s%s",type->name,inherited[id]?" (Prefab)":"");
      const bool expanded=section_header("component",header);
      const bool removable=expanded && editable && authored[id];
      if(pending) {
        const ImVec2 min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
        const float radius=std::max(1.5f,ImGui::GetFontSize()*.16f);
        ImGui::GetWindowDrawList()->AddCircleFilled({max.x-(removable?ImGui::GetFrameHeight():ImGui::GetStyle().FramePadding.x)-radius,(min.y+max.y)*.5f},radius,ImGui::GetColorU32(ImGuiCol_PlotHistogram),8);
      }
      const char *help=component_help(type_name);
      item_tooltip("%s%s%zu local field overrides%s%s",help?help:type->name,help?"\n":" · ",local_count,inherited[id]?" · Prefab inheritance":"",pending?" · Unapplied / error":"");
      if(reveal_component) {ImGui::SetScrollHereY(.2f);reveal_component_object_=sdk::scene_end;reveal_component_=UINT16_MAX;}
      if(!expanded) {ImGui::PopID();continue;}
      if(removable && section_remove_button("##remove component",inherited[id]?"Remove this entity's changes and use the prefab's values":"Remove component")) {
        const float scroll_y=ImGui::GetScrollY();
        if(pending_drafts()) notice_="Apply or discard inspector edits before removing components.";
        else edit([&](auto &error) { return scene_.edit_component(index, id, false, error); });
        remember_inspector_scroll(scroll_y);
        ImGui::TreePop();ImGui::PopID();return;
      }
      if(draw_component_need(index,type->name)) {ImGui::TreePop();ImGui::PopID();return;}
      if(draw_collision_tools(root,index,*type)) {ImGui::TreePop();ImGui::PopID();return;}
#ifndef __EMSCRIPTEN__
      if(type_name=="ParticleEmitter3D" && editable && authored[id] && !inherited[id] && !entity.prefab) {
        const bool make=ImGui::Button("Make an effect file");
        item_tooltip("Saves this effect as a .vfx3d.json file and plays that here. In the VFX panel you can then change everything about it.");
        if(make) {ImGui::TreePop();ImGui::PopID();make_effect_file(root,documents,index);return;}
      }
      if(native_editor) {
        const float scroll_y=ImGui::GetScrollY();
        const bool attempted=draw_three_d_inspector(root,index,id);
        ImGui::TreePop();ImGui::PopID();
        if(attempted) {remember_inspector_scroll(scroll_y);return;}
        continue;
      }
#endif
      std::array<const char *, sdk::max_component_fields> values{};
      const auto apply = [&](const sdk::SceneComponent *component) {
        if(!component) return;
        for(auto i = component->first_field; i != sdk::scene_end; i = scene_.field(i).next) {
          const auto &field = scene_.field(i);
          values[field.field] = field.value;
        }
      };
      apply(authored[id]);
      const auto local = values;
      values.fill(nullptr);
      apply(inherited[id]);
      const SpritePreview *sprite = nullptr;
      if(std::string_view(type->name) == "Sprite") {
        if(const auto *asset = typed_field(*type, "asset", sdk::FieldType::Path)) {
          const auto i = asset - type->fields;
          const auto *stem = local[i] ? local[i] : values[i];
          if(stem && *stem) sprite = &sprite_descriptor(root, stem, true);
        }
      }
      const auto *descriptor = sprite && !sprite->descriptor_error ? &sprite->descriptor : nullptr;
      const DoorFields door(*type);
      const auto effective_door_value = [&](const sdk::FieldInfo *field) -> const char * {
        if(!field) return nullptr;
        const auto i = field - type->fields;
        if(local[i] || values[i]) return local[i] ? local[i] : values[i];
        const auto *value = exported_default(registry_, type->name, field->name);
        return value ? value->c_str() : nullptr;
      };
      const auto *target = effective_door_value(door.scene);
      const auto order = field_order(*type);
      const auto origin_of=[&](uint8_t member,const char *value) {
        return local[member]?FieldOrigin::Local:values[member]?FieldOrigin::Prefab:value?FieldOrigin::Default:FieldOrigin::Unknown;
      };
      for(uint8_t position = 0; position < type->field_count; ++position) {
        const auto i = order[position];
        const auto &field = type->fields[i];
#ifndef __EMSCRIPTEN__
        // One swatch edits an SDK component's three colour channels as one step; the numbers stay below it.
        if(const std::string_view red=field.name;editable && type->field_count-position>2 && help && color_field(type_name,red)) {
          std::array<const sdk::FieldInfo *,3> channels{&field,type->fields+order[position+1],type->fields+order[position+2]};
          float rgb[3];
          bool changed=false;
          for(size_t channel=0;channel<3;++channel) {
            const auto member=channels[channel]-type->fields;
            changed|=local[member]!=nullptr;
            char buffer[sdk::max_value_text];
            const char *text=local[member]?local[member]:values[member]?values[member]:field_default(registry_,*type,*channels[channel],buffer);
            uint32_t number=255;
            if(text) sdk::parse_value(sdk::FieldType::UInt32,text,&number);
            rgb[channel]=float(std::min(number,255u))/255.0f;
          }
          field_label(color_field(type_name,red),0.0f,changed);
          const std::string swatch="##color "+std::string(red);
          const bool applied=color_edit_button(swatch.c_str(),rgb);
          if(applied) {
            std::vector<std::pair<std::string,std::string>> edits;
            for(size_t channel=0;channel<3;++channel)
              edits.emplace_back(channels[channel]->name,std::to_string(unsigned(std::lround(std::clamp(rgb[channel],0.0f,1.0f)*255.0f))));
            remember_inspector_scroll(ImGui::GetScrollY());
            commit_three_d(index,type->name,edits);
            ImGui::TreePop();ImGui::PopID();return;
          }
        }
#endif
        if(type_name=="Transform2D" && std::string_view(field.name)=="x") {
          const auto *y_field=sdk::find_field(*type,"y");
          if(y_field && y_field->type==sdk::FieldType::Float) {
            const auto y_index=static_cast<uint8_t>(y_field-type->fields);
            field_label("Position XY",0.0f,local[i] || local[y_index]);
            field_tooltip(*type,field,origin_of(i,""),entity.base);
            if(ImGui::BeginTable("##position_xy",2,ImGuiTableFlags_SizingStretchSame)) {
              const auto draw_axis=[&](uint8_t axis_index) {
                const auto &axis=type->fields[axis_index];
                char axis_default[sdk::max_value_text];
                const char *axis_value=local[axis_index]?local[axis_index]:values[axis_index];
                if(!axis_value) axis_value=field_default(registry_,*type,axis,axis_default);
                ImGui::TableNextColumn();
                ImGui::PushID(axis_index);
                auto &draft=inline_fields_[{index,id,axis_index}];
                const char *text_value=axis_value?axis_value:"";
                if(draft.key!=entity.key || !draft.pending()) {draft.key=entity.key;draft.value=draft.original=text_value;draft.error.clear();}
                const auto &style=ImGui::GetStyle();
                const float action_width=ImGui::GetFrameHeight()+style.ItemSpacing.x;
                const float input_width=std::max(0.0f,ImGui::GetContentRegionAvail().x-action_width);
                std::string normalized;
                if(numeric_box("##field value",draft.value,draft.original,draft.error,axis.type,normalized,input_width,1.0f)) {
                  const std::string_view updated=normalized;
                  if(defer_field_edit(id,axis_index,&updated)) draft.value=draft.original=normalized;
                  else draft.error="Finish the current inspector edit first.";
                }
                bool reset=false;
                if(local[axis_index]) {
                  ImGui::SameLine();
                  reset=reset_icon_button("##reset_default");
                  char reset_buffer[sdk::max_value_text];
                  const auto *destination=values[axis_index]?values[axis_index]:field_default(registry_,*type,axis,reset_buffer);
                  item_tooltip("Remove this local override. Destination: %s",destination?(*destination?destination:"\"\""):"Default unavailable");
                }
                if(reset) {
                  draft.error.clear();
                  if(defer_field_edit(id,axis_index,nullptr,true)) draft.value=draft.original;
                  else draft.error="Finish the current inspector edit first.";
                }
                if(!draft.error.empty()) ImGui::TextWrapped("%s",draft.error.c_str());
                ImGui::PopID();
              };
              draw_axis(i);
              draw_axis(y_index);
              ImGui::EndTable();
            }
            continue;
          }
        }
        if(type_name=="Transform2D" && std::string_view(field.name)=="y") continue;
        const bool door_picker = door.has(field);
        char default_buffer[sdk::max_value_text];
        const auto *value = door_picker ? effective_door_value(&field) : local[i] ? local[i] : values[i];
        if(!value) value = field_default(registry_, *type, field, default_buffer);
        const bool category = is_collision_category(*type, field);
        const bool mask_field = is_collision_mask(*type, field);
        const char *text = value ? value : category ? "0" : mask_field ? "4294967295" : "";
        const auto &action_style=ImGui::GetStyle();
        const float reset_action_width=ImGui::GetFrameHeight();
        // Keep value boxes fixed-width when an override creates the reset button.
        const float action_width=reset_action_width+action_style.ItemSpacing.x;
        const auto picker=sprite_field(*type,field);
        const bool numeric_field=!field.choice_count && !mask_field && (field.type==sdk::FieldType::Float || field.type==sdk::FieldType::Int32 || field.type==sdk::FieldType::UInt32);
        const auto *asset=asset_field(*type,field);
#ifndef __EMSCRIPTEN__
        const std::string_view rig_field=type_name=="Animator3D"?std::string_view(field.name):std::string_view();
        const bool bone_field=rig_field=="upper_bone", clip_field=bone_field || rig_field=="clip" || rig_field=="upper_clip";
#else
        constexpr bool clip_field=false;
#endif
        const bool parent_field=type_name=="Parent3D" && std::string_view(field.name)=="parent";
        const bool entity_field=field.type==sdk::FieldType::Entity;
        // A portal's two ends and a member's room must name a Zone3D entity: the scene refuses
        // any other target at load, so the picker offers only rooms.
        const bool zone_field=entity_field &&
          ((type_name=="Portal3D" && (std::string_view(field.name)=="zone_a"||std::string_view(field.name)=="zone_b"))||
           (type_name=="ZoneMember3D" && std::string_view(field.name)=="zone"));
        const bool direct_text_field=editable && picker==SpriteField::Other && !door_picker && !category && !field.choice_count && !asset && !clip_field &&
          (field.type==sdk::FieldType::String || field.type==sdk::FieldType::Path);
        const float trailing_width=action_width;
        const auto origin=origin_of(i,value);
        if(editable) {
          // Checkboxes for a mask fill several rows, so they start under the label.
          if(mask_field) local[i]?ImGui::TextUnformatted(field.name):ImGui::TextDisabled("%s",field.name);
          else field_label(field.name,trailing_width,local[i]!=nullptr);
        } else {
          ImGui::TextWrapped("%s: %s",field.name,value?(*value?value:"\"\""):"Default unavailable");
        }
        field_tooltip(*type,field,origin,entity.base);
        ImGui::PushID(i);
        const float value_x=ImGui::GetCursorPosX();
        std::optional<std::string_view> selection;
        if(editable && door_picker) selection = draw_door_field(root, documents, &field == door.scene, text,
                                                               target ? target : "", door.scene_capacity(), trailing_width);
        else if(editable && picker!=SpriteField::Other) selection=pick_sprite(documents,picker,text,descriptor,trailing_width);
        std::string category_value;
        if(editable && asset) {
          if(auto chosen=pick_asset(documents,*asset,text,trailing_width)) {category_value=std::move(*chosen);selection=category_value;}
        }
#ifndef __EMSCRIPTEN__
        if(editable && clip_field) {
          std::vector<std::string> names;
          const char *blank=bone_field?"No bone (blank)":rig_field=="clip"?"Rest pose (blank)":"Follow the body (blank)";
          if(const auto chosen=pick_string(blank,text,[&](const auto &option) {
            const auto *file=typed_field(*type,bone_field?"skeleton":"animations",sdk::FieldType::Path);
            const auto member=file-type->fields;
            const char *path=local[member]?local[member]:values[member]?values[member]:"";
            names=rig_names(path,bone_field?"bones":"clips");
            for(const auto &name:names) {
              option(name);
              // The list opens with the current bone focused; that only counts once the keyboard is used.
              if(bone_field && (ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible))) point_at_bone(index,name);
            }
            if(names.empty()) ImGui::TextDisabled("%s",bone_field?"Choose a skeleton file with named bones.":"Choose an animations file to list its clips.");
          },sdk::string_field_size,trailing_width)) {category_value.assign(*chosen);selection=category_value;}
        }
#endif
        if(editable && category) {
          if(const auto choice = pick_collision_category(collision_categories_,text,trailing_width)) {
            category_value = std::to_string(*choice);
            selection = category_value;
          }
        }
        if(editable && mask_field) {
          if(const auto chosen = pick_collision_mask(collision_categories_, text)) {
            category_value = std::to_string(*chosen);
            selection = category_value;
          }
        }
        if(editable && field.choice_count) {
          ImGui::SetNextItemWidth(std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width));
          if(const auto choice = pick_field_choice(field, text)) {
            category_value = std::to_string(*choice);
            selection = category_value;
          }
        } else if(editable && field.type == sdk::FieldType::Bool) {
          bool checked = false;
          sdk::parse_value(field.type, text, &checked);
          if(ImGui::Checkbox("##bool value", &checked)) selection = checked ? "true" : "false";
        }
        if(editable && !field.choice_count && (numeric_field || direct_text_field)) {
          auto &inline_field=inline_fields_[{index,id,i}];
          if(inline_field.key!=entity.key || !inline_field.pending()) {inline_field.key=entity.key;inline_field.value=inline_field.original=text;inline_field.error.clear();}
          // A named category also has its number in a box, under the list of names.
          if(category) ImGui::SetCursorPosX(value_x);
          const float input_width=std::max(0.0f,ImGui::GetContentRegionAvail().x-trailing_width);
          if(numeric_field) {
            std::string normalized;
            if(numeric_box("##field value",inline_field.value,inline_field.original,inline_field.error,field.type,normalized,input_width,field.type==sdk::FieldType::Float?0.1f:1.0f)) {
              const std::string_view updated=normalized;
              if(defer_field_edit(id,i,&updated)) inline_field.value=inline_field.original=normalized;
              else inline_field.error="Finish the current inspector edit first.";
            }
          } else {
            const bool enter=ImGui::InputText("##field value",&inline_field.value,ImGuiInputTextFlags_EnterReturnsTrue|ImGuiInputTextFlags_AutoSelectAll);
            if(ImGui::IsItemEdited()) inline_field.error.clear();
            const bool finished=enter||ImGui::IsItemDeactivatedAfterEdit();
            item_tooltip("Edit directly; commits on Enter or when focus leaves the field.");
            const auto capacity=sdk::text_field_size(field.type);
            if(capacity && inline_field.value.size()>=static_cast<size_t>(capacity))
              ImGui::TextDisabled("Maximum %d UTF-8 bytes.",capacity-1);
            if(finished && inline_field.pending()) {
              remember_inspector_scroll(ImGui::GetScrollY());
              const std::string_view updated=inline_field.value;
              if(edit_scene_field(index,id,i,&updated)) inline_field.original=inline_field.value;
              else inline_field.error=notice_;
              ImGui::PopID();ImGui::TreePop();ImGui::PopID();return;
            }
          }
          if(!inline_field.error.empty()) ImGui::TextWrapped("%s",inline_field.error.c_str());
        }
        if(editable && entity_field) {
          const auto *room=sdk::component_info<sdk::Zone3D>();
          const uint16_t room_id=zone_field&&room?scene_.type_id(room->name):UINT16_MAX;
          if(auto chosen=pick_entity_reference(scene_,"##entity reference",text,parent_field?index:sdk::scene_end,trailing_width,room_id)) {
            category_value=std::move(*chosen);selection=category_value;
          }
        }
        // What is wrong with the value, or what a blank one does. Drawn under the whole row.
        const auto describe_value=[&] {
          if(picker==SpriteField::Clip) describe_clip(text,descriptor);
          else if(picker==SpriteField::Asset && sprite && sprite->descriptor_error) ImGui::TextWrapped("%s",sprite->descriptor_error);
          else if(door_picker) describe_door_field(root,&field==door.scene,text,target?target:"",door.scene_capacity());
        };
        if(!editable) { describe_value(); ImGui::PopID(); continue; }
        if(selection && (!local[i] || *selection != local[i])) {
          remember_inspector_scroll(ImGui::GetScrollY());
          edit_scene_field(index,id,i,&*selection);
          ImGui::PopID();
          ImGui::TreePop();ImGui::PopID();
          return;
        }
        if(local[i]) {
          ImGui::SameLine();
          if(reset_icon_button("##reset_default")) {
            if(numeric_field) {
              if(!defer_field_edit(id,i,nullptr,true)) notice_="Finish the current inspector edit first.";
            } else {
              remember_inspector_scroll(ImGui::GetScrollY());
              edit_scene_field(index,id,i,nullptr);
              ImGui::PopID();ImGui::TreePop();ImGui::PopID();return;
            }
          }
          char reset_buffer[sdk::max_value_text];
          const auto *destination=values[i]?values[i]:field_default(registry_,*type,field,reset_buffer);
          item_tooltip("Remove this local override. Destination: %s",destination?(*destination?destination:"\"\""):"Default unavailable");
        }
        describe_value();
        if(entity_field) {
          const auto target=resolve_entity_reference(scene_,text);
          if(target.state==EntityReference::State::Missing)
            ImGui::TextWrapped("Target %s is not a placed entity in this scene. Choose another entity or None.",text);
          else if(target.state==EntityReference::State::Placed && compact_button(parent_field?"Select parent":"Select target"))
            selected_=target.object;
        }
        ImGui::PopID();
      }
      ImGui::TreePop();
      ImGui::PopID();
    }
  }

  const ScenePreview::DoorDestination *ScenePreview::chosen_door_destination(const fs::path &root, const char *scene, int scene_capacity) {
    return *scene && std::string_view(scene).size() < static_cast<size_t>(scene_capacity) && sdk::valid_project_relative_path(scene)
      ? &door_destination(root, scene) : nullptr;
  }

  void ScenePreview::describe_door_field(const fs::path &root, bool scene_field, const char *value, const char *scene,
                                         int scene_capacity) {
    const auto *destination = chosen_door_destination(root, scene, scene_capacity);
    const bool valid_scene = destination && destination->error.empty();
    const auto capacity = scene_field ? scene_capacity : sdk::string_field_size;
    if(std::string_view(value).size() >= static_cast<size_t>(capacity))
      ImGui::TextWrapped("Door.%s can hold at most %d UTF-8 bytes.", scene_field ? "scene" : "arrival", capacity - 1);
    else if(scene_field && *value && !sdk::valid_project_relative_path(value))
      ImGui::TextWrapped("Door.scene must be a project-relative path using /.");
    else if(scene_field && destination && !valid_scene)
      ImGui::TextWrapped("Destination scene: %s", destination->error.c_str());
    else if(!scene_field && *value) {
      if(!valid_scene) ImGui::TextWrapped("Cannot resolve this arrival without a valid destination scene.");
      else if(!std::binary_search(destination->arrivals.begin(), destination->arrivals.end(), value))
        ImGui::TextWrapped("No entity with this name and Transform2D in the saved destination scene.");
    }
  }

  std::optional<std::string_view> ScenePreview::draw_door_field(const fs::path &root, Documents &documents,
                                                               bool scene_field, const char *value, const char *scene,
                                                               int scene_capacity, float trailing_width) {
    const auto *destination = chosen_door_destination(root, scene, scene_capacity);
    const auto capacity = scene_field ? scene_capacity : sdk::string_field_size;
    const char *blank = scene_field ? "No destination scene (blank)" : "No arrival name (blank)";
    return pick_string(blank, value, [&](const auto &option) {
      if(scene_field) {
        if(ImGui::IsWindowAppearing()) documents.refresh_files();
        for(const auto &path : documents.scene_paths()) option(path);
        if(documents.scene_paths().empty()) ImGui::TextDisabled("No .scene files found.");
      } else {
        if(destination && ImGui::IsWindowAppearing()) door_destination(root, scene, true);
        if(!destination || !destination->error.empty()) {
          ImGui::TextDisabled("Choose a valid destination scene to list arrivals.");
        } else {
          for(const auto &name : destination->arrivals) option(name);
          if(destination->arrivals.empty()) ImGui::TextDisabled("No named entities with Transform2D in the saved scene.");
        }
      }
    }, capacity, trailing_width);
  }
}
