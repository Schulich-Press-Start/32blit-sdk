#include "scene_preview_internal.hpp"
#include "documents.hpp"
#include "project.hpp"
#include "toolbar.hpp"
#ifndef __EMSCRIPTEN__
#include "shapes_3d.hpp"
#include "three_d_transform.hpp"
#endif

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <cstring>

namespace editor {
#ifndef __EMSCRIPTEN__
  bool ScenePreview::reparent_entity(uint32_t object,uint32_t parent,bool reset_parent) {
    if(!three_d_context_ || !three_d() || !writable_ || object>=scene_.objects().size() ||
       scene_.objects()[object].prefab || scene_.objects()[object].source!=0) {
      notice_="Only editable 3D scene entities can be reparented.";return false;
    }
    if(parent!=sdk::scene_end && (parent>=scene_.objects().size() || scene_.objects()[parent].prefab)) {
      notice_="Choose a placed entity as the new parent.";return false;
    }
    if(pending_drafts()) {notice_="Apply or discard inspector edits before reparenting.";return false;}
    const auto complete_reparent=[&](bool ok) {
      if(ok) {selected_=object;expand_parent_once_=parent;}
      return ok;
    };

    const sdk::ComponentInfo *parent_type=nullptr,*transform_type=nullptr;
    for(uint16_t id=0;id<type_count_;++id) {
      const auto *type=scene_.type(id);if(!type) continue;
      if(std::string_view(type->name)=="Parent3D") parent_type=type;
      else if(std::string_view(type->name)=="Transform3D") transform_type=type;
    }
    const auto *parent_field_info=parent_type?sdk::find_field(*parent_type,"parent"):nullptr;
    if(!parent_type || !parent_field_info || !transform_type) {notice_="Parent3D and Transform3D metadata are required.";return false;}
    const uint8_t parent_field=static_cast<uint8_t>(parent_field_info-parent_type->fields);
    const auto field_value=[&](uint32_t index,uint16_t component,uint8_t field)->std::optional<std::string_view> {
      if(index>=scene_.objects().size()) return std::nullopt;
      const auto &entry=scene_.objects()[index];
      for(uint32_t c=entry.first_component;c!=sdk::scene_end;c=scene_.component(c).next) if(scene_.component(c).type==component)
        for(uint32_t f=scene_.component(c).first_field;f!=sdk::scene_end;f=scene_.field(f).next)
          if(scene_.field(f).field==field) return std::string_view(scene_.field(f).value);
      return std::nullopt;
    };
    const auto inherited_parent=[&](uint32_t index)->std::string_view {
      const auto *prefab=prefab_for(scene_.objects()[index]);
      if(prefab) for(uint32_t i=0;i<scene_.objects().size();++i) if(&scene_.objects()[i]==prefab)
        if(const auto value=field_value(i,parent_type->id,parent_field)) return *value;
      return "null";
    };
    const auto effective_parent=[&](uint32_t index)->std::string_view {
      if(const auto value=field_value(index,parent_type->id,parent_field)) return *value;
      return inherited_parent(index);
    };
    const auto resolve_parent=[&](std::string_view reference) {
      if(reference.empty() || reference=="null") return sdk::scene_end;
      if(reference.front()=='@') reference.remove_prefix(1);
      for(uint32_t i=0;i<scene_.objects().size();++i)
        if(!scene_.objects()[i].prefab && reference==scene_.objects()[i].key) return i;
      return sdk::scene_end;
    };

    const auto local_reference=field_value(object,parent_type->id,parent_field);
    const std::string_view current_reference=effective_parent(object);
    uint32_t current_parent=resolve_parent(current_reference);
    if(!current_reference.empty() && current_reference!="null" && current_parent==sdk::scene_end) {
      notice_="The current Parent3D target is missing.";return false;
    }
    if(reset_parent) {
      if(!local_reference) return complete_reparent(true);
      const auto inherited=inherited_parent(object);
      parent=resolve_parent(inherited);
      if(inherited!="null" && parent==sdk::scene_end) {notice_="The inherited Parent3D target is missing.";return false;}
    }
    if(parent!=sdk::scene_end && parent==object) {notice_="An entity cannot parent itself.";return false;}
    if(parent==current_parent) {
      if(!reset_parent) return complete_reparent(true);
      const bool was_ready=refresh_three_d();
      bool prepared=false;
      return complete_reparent(edit([&](auto &error) {
        return scene_.edit_field(object,parent_type->id,parent_field,nullptr,error) &&
               accept_three_d_edit(object,"Parent3D",was_ready,prepared,error);
      }));
    }

    if(parent!=sdk::scene_end) {
      uint32_t cursor=parent,guard=0;
      while(cursor!=sdk::scene_end && guard++<scene_.objects().size()) {
        if(cursor==object) {notice_="Cannot reparent an entity beneath itself or one of its descendants.";return false;}
        const auto next_reference=effective_parent(cursor);
        const uint32_t next=resolve_parent(next_reference);
        if(next_reference!="null" && !next_reference.empty() && next==sdk::scene_end) {notice_="An existing Parent3D target is missing.";return false;}
        cursor=next;
      }
      if(cursor!=sdk::scene_end) {notice_="Cannot reparent into a cyclic hierarchy.";return false;}
    }

    sdk::Affine3D world,parent_world{};
    if(!prepared_world_transform(object,world) ||
       (parent!=sdk::scene_end && !prepared_world_transform(parent,parent_world))) {
      notice_="Cannot preserve world pose because a Transform3D world matrix is unavailable.";return false;
    }
    sdk::Transform3D local;
    if(!local_transform_for_world_pose(world,parent_world,local)) {
      notice_="Cannot keep the world pose: the new local transform would require shear, reflection, or a singular scale.";
      return false;
    }
    const std::pair<const char *,float> fields[]={{"x",local.x},{"y",local.y},{"z",local.z},
      {"rotation_x",local.rotation_x},{"rotation_y",local.rotation_y},{"rotation_z",local.rotation_z},{"rotation_w",local.rotation_w},
      {"scale_x",local.scale_x},{"scale_y",local.scale_y},{"scale_z",local.scale_z}};
    std::vector<std::pair<std::string,std::string>> values;
    values.reserve(sizeof(fields)/sizeof(fields[0]));
    for(const auto &[name,value]:fields) {
      char text[sdk::max_value_text];
      if(sdk::format_value(sdk::FieldType::Float,&value,text,sizeof(text))<0) {notice_="Cannot format the preserved Transform3D.";return false;}
      values.emplace_back(name,text);
    }
    const std::string parent_value=parent==sdk::scene_end?"null":std::string("@")+scene_.objects()[parent].key;
    bool prepared=false;
    // prepared_world_transform() above already needed a scene that prepares.
    return complete_reparent(edit([&](sdk::SceneError &error) {
      if(!write_three_d_fields(object,"Transform3D",values,error)) return false;
      if(reset_parent) {
        if(!scene_.edit_field(object,parent_type->id,parent_field,nullptr,error)) return false;
      } else {
        const std::string_view reference=parent_value;
        if(!scene_.edit_field(object,parent_type->id,parent_field,&reference,error)) return false;
      }
      return accept_three_d_edit(object,"Parent3D",true,prepared,error);
    }));
  }
#endif

  // One list per kind of file that can be placed: choosing a file adds the entity. Returns true when the popup is done.
  bool ScenePreview::draw_add_asset([[maybe_unused]] const Project &project, Documents &documents) {
    bool done=false;
    const auto list=[&](const char *label,const std::vector<std::string> &files,const char *none,const auto &help,const auto &place) {
      ImGui::SetNextItemWidth(-FLT_MIN);
      if(!ImGui::BeginCombo((std::string("##")+label).c_str(),label,ImGuiComboFlags_HeightLarge)) return;
      for(const auto &file:files) {
        const bool fits=file.size()<static_cast<size_t>(sdk::path_field_size);
        ImGui::PushID(file.c_str());
        ImGui::BeginDisabled(!fits);
        if(ImGui::Selectable("##file",false,0,{ImGui::CalcTextSize(file.c_str()).x,0})) {place(file);done=true;}
        ImGui::EndDisabled();
        ImGui::GetWindowDrawList()->AddText(ImGui::GetItemRectMin(),ImGui::GetColorU32(fits?ImGuiCol_Text:ImGuiCol_TextDisabled),file.c_str());
        if(!fits && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("This path is too long for a scene. Shorten the file or folder names.");
        ImGui::PopID();
      }
      if(files.empty()) {ImGui::TextDisabled("%s",none);help();}
      ImGui::EndCombo();
    };
    const auto new_sprite=[] {ImGui::TextUnformatted("In the Sprites panel, click + to make one from a PNG.");};
    if(!three_d()) {
      list("Add sprite...",documents.sprite_stems(),"No sprites in this project.",new_sprite,[&](const std::string &file) {place_sprite_in_view(file);});
      return done;
    }
#ifndef __EMSCRIPTEN__
    const auto new_ui=[&] {if(ImGui::Selectable("Create a UI layout...")) {documents.request_new_ui_layout();done=true;}};
    const auto layouts=documents.files_ending({".ui.json"});
    ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::BeginCombo("##Add shape...","Add shape...",ImGuiComboFlags_HeightLarge)) {
      for(const auto &choice:shape_choices_3d) {
        if(ImGui::Selectable(choice.label)) {add_shape(project,choice,shape_collider_);documents.refresh_files();done=true;}
        item_tooltip("%s",choice.help);
      }
      ImGui::Separator();
      ImGui::Checkbox("Add a Collider3D",&shape_collider_);
      item_tooltip("Characters and physics objects stop at the shape.\nTurn this off for shapes that are only decoration.");
      ImGui::EndCombo();
    }
    list("Add mesh...",documents.files_ending({".mesh.json"}),"No meshes in this project.",
         [&] {if(ImGui::Selectable("Import a model...")) {documents.request_import_model();done=true;}},
         [&](const std::string &file) {place_three_d(project,Placement3D::Mesh,file);});
    list("Add sprite...",documents.sprite_stems(),"No sprites in this project.",new_sprite,[&](const std::string &file) {place_three_d(project,Placement3D::Sprite,file);});
    list("Add effect...",documents.files_ending({".vfx3d.json"}),"No 3D effects in this project.",
         [&] {if(ImGui::Selectable("Create a 3D effect...")) {documents.request_new_vfx(true);done=true;}},
         [&](const std::string &file) {place_three_d(project,Placement3D::Effect,file);});
    list("Add UI in the world...",layouts,"No UI layouts in this project.",new_ui,[&](const std::string &file) {place_three_d(project,Placement3D::WorldUi,file);});
    list("Add full-screen UI...",layouts,"No UI layouts in this project.",new_ui,[&](const std::string &file) {place_three_d(project,Placement3D::ScreenUi,file);});
    item_tooltip("A menu that covers the game screen. While it is open, the game is dimmed and paused.\nUncheck visible to keep it closed until your code opens it.");
#endif
    return done;
  }

  void ScenePreview::draw_add_object(const Project &project, Documents &documents, bool prefab) {
    if(compact_button(prefab ? "Add prefab..." : "Add entity...")) {
      object_key_.clear();base_key_.clear();action_error_.clear();
      if(!prefab) documents.refresh_files();
      ImGui::OpenPopup("New scene object");
    }
    if(!ImGui::BeginPopup("New scene object")) return;
    if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
    const bool enter = ImGui::InputText("Key", &object_key_, ImGuiInputTextFlags_EnterReturnsTrue);
    if(ImGui::IsItemEdited()) action_error_.clear();
    if(!prefab && ImGui::BeginCombo("Prefab", base_key_.empty() ? "None" : base_key_.c_str())) {
      if(ImGui::Selectable("None", base_key_.empty())) base_key_.clear();
      for(const auto &object : scene_.objects()) if(object.prefab && ImGui::Selectable(object.key, base_key_ == object.key)) base_key_ = object.key;
      ImGui::EndCombo();
    }
    const bool valid=!object_key_.empty() && object_key_.size()<sdk::string_field_size;
    ImGui::BeginDisabled(!valid);
    if((ImGui::Button("Create") || enter) && valid) {
      if(edit([&](auto &error) { return scene_.add_object(object_key_, base_key_, prefab, error); })) {
        const auto added = static_cast<uint32_t>(scene_.objects().size() - 1);
        if(prefab) show_prefab(added);
        else { selected_ = added; show_scene(); }
        ImGui::CloseCurrentPopup();
      } else action_error_=notice_;
    }
    ImGui::EndDisabled();ImGui::SameLine();
    if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    if(!action_error_.empty()) ImGui::TextWrapped("%s", action_error_.c_str());
    if(!prefab) {
      ImGui::SeparatorText("Or add to the view");
      if(draw_add_asset(project,documents)) ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }

  const sdk::SceneObject *ScenePreview::prefab_for(const sdk::SceneObject &object) const {
    if(!*object.base) return nullptr;
    const auto &objects = scene_.objects();
    const auto base = std::find_if(objects.begin(), objects.end(), [&](const auto &candidate) {
      return candidate.prefab && std::string_view(candidate.key) == object.base;
    });
    return base != objects.end() ? &*base : nullptr;
  }

  void ScenePreview::draw_objects(const Project &project,bool prefabs,Documents &documents) {
    if(map_only_) {ImGui::TextDisabled("Entities and prefabs belong to scene tabs.");return;}
    if(!ready(project)) return;
    // The Collision Categories dialog saves names without reloading scenes.
    if(collision_categories_ != project.collision_categories()) collision_categories_ = project.collision_categories();
    const char *filename=path_.c_str()+(path_.find_last_of('/')+1);
    ImGui::TextUnformatted(filename);item_tooltip("Scene: %s",path_.c_str());
    const char *status=dirty(false)?"Authoring · Unsaved":"Authoring · Saved";
    toolbar_next(status);ImGui::TextDisabled("%s",status);
    if(compact_button("Scene actions...")) ImGui::OpenPopup("Scene inspector actions");
    bool applied=false;
    if(ImGui::BeginPopup("Scene inspector actions")) {
      ImGui::TextWrapped("Scene: %s",path_.c_str());
      if(ImGui::MenuItem("Reveal viewport")) reveal_requested_=true;
      if(ImGui::MenuItem("Expand components")) component_disclosure_=1;
      if(ImGui::MenuItem("Collapse components")) component_disclosure_=-1;
      if(pending_drafts()) {
        ImGui::Separator();
        if(ImGui::MenuItem("Apply all inspector edits")) {apply_drafts();applied=true;}
        if(ImGui::MenuItem("Discard all inspector edits")) discard_drafts();
      }
      ImGui::EndPopup();
    }
    if(applied) return;
    if(writable_) {
      toolbar_next(prefabs?"Add prefab...":"Add entity...");
      draw_add_object(project,documents,prefabs);
    }
    auto &filter=prefabs?prefab_filter_:entity_filter_;auto &selection=prefabs?selected_prefab_:selected_;
    const sdk::ComponentInfo *parent_type=nullptr;
    uint8_t parent_field=UINT8_MAX;
    if(!prefabs && three_d()) for(uint16_t type=0;type<type_count_;++type) {
      const auto *info=scene_.type(type);
      if(!info || std::string_view(info->name)!="Parent3D") continue;
      for(uint8_t field=0;field<info->field_count;++field) if(std::string_view(info->fields[field].name)=="parent") {
        parent_type=info;parent_field=field;break;
      }
      break;
    }

    const auto parent_key_for=[&](uint32_t object)->std::string_view {
      if(!parent_type || object>=scene_.objects().size()) return {};
      const auto &entry=scene_.objects()[object];
      for(uint32_t c=entry.first_component;c!=sdk::scene_end;c=scene_.component(c).next) if(scene_.component(c).type==parent_type->id)
        for(uint32_t f=scene_.component(c).first_field;f!=sdk::scene_end;f=scene_.field(f).next) if(scene_.field(f).field==parent_field) {
          std::string_view reference=scene_.field(f).value;
          if(reference.empty() || reference=="null") return {};
          if(reference.front()=='@') reference.remove_prefix(1);
          return reference;
        }
      return {};
    };
    // Entities and Prefabs share one list layout: sort toggle, then filter. Each list keeps its own sort.
    bool &sort_by_name=prefabs?sort_prefabs_by_name_:sort_entities_by_name_;
    {
      const float sort_width=std::max(ImGui::CalcTextSize("Sort: Scene order").x,ImGui::CalcTextSize("Sort: Name").x)+ImGui::GetStyle().FramePadding.x*2.0f;
      if(compact_button(sort_by_name?"Sort: Name":"Sort: Scene order",sort_width)) sort_by_name=!sort_by_name;
      toolbar_next("Filter");
    }

    const auto by_entity_name=[&](uint32_t a,uint32_t b) {
      const auto &left=scene_.objects()[a],&right=scene_.objects()[b];
      const std::string_view l=*left.name?left.name:left.key,r=*right.name?right.name:right.key;
      return l==r?std::string_view(left.key)<std::string_view(right.key):l<r;
    };
    auto &hierarchy=entity_hierarchy_;
    const size_t object_count=scene_.objects().size();
    if(parent_type && (hierarchy.revision!=revision_ || hierarchy.epoch!=three_d_epoch_ || hierarchy.component!=parent_type->id ||
                       hierarchy.field!=parent_field || hierarchy.sorted!=sort_entities_by_name_ || hierarchy.parent.size()!=object_count)) {
      hierarchy.order.clear();hierarchy.order.reserve(object_count);
      hierarchy.parent.assign(object_count,sdk::scene_end);
      hierarchy.first_child.assign(object_count,sdk::scene_end);
      hierarchy.next_sibling.assign(object_count,sdk::scene_end);
      std::vector<std::pair<std::string_view,uint32_t>> keys;keys.reserve(object_count);
      for(uint32_t i=0;i<object_count;++i) if(!scene_.objects()[i].prefab) {
        hierarchy.order.push_back(i);keys.emplace_back(scene_.objects()[i].key,i);
      }
      if(sort_entities_by_name_) std::stable_sort(hierarchy.order.begin(),hierarchy.order.end(),by_entity_name);
      std::stable_sort(keys.begin(),keys.end(),[](const auto &a,const auto &b) {return a.first<b.first;});
      const auto resolve_parent=[&](std::string_view key) {
        const auto found=std::lower_bound(keys.begin(),keys.end(),key,[](const auto &entry,std::string_view value) {return entry.first<value;});
        return found!=keys.end() && found->first==key?found->second:sdk::scene_end;
      };
      for(uint32_t i:hierarchy.order) if(const auto key=parent_key_for(i);!key.empty()) hierarchy.parent[i]=resolve_parent(key);
      std::vector<uint32_t> last_child(object_count,sdk::scene_end);
      for(uint32_t i:hierarchy.order) {
        const uint32_t parent=hierarchy.parent[i];if(parent==sdk::scene_end || parent==i) continue;
        if(hierarchy.first_child[parent]==sdk::scene_end) hierarchy.first_child[parent]=i;
        else hierarchy.next_sibling[last_child[parent]]=i;
        last_child[parent]=i;
      }
      hierarchy.revision=revision_;hierarchy.epoch=three_d_epoch_;hierarchy.component=parent_type->id;
      hierarchy.field=parent_field;hierarchy.sorted=sort_entities_by_name_;
    }
    if(parent_type) {
      hierarchy.visible.resize(object_count);std::fill(hierarchy.visible.begin(),hierarchy.visible.end(),0);
      hierarchy.visited.resize(object_count);std::fill(hierarchy.visited.begin(),hierarchy.visited.end(),0);
    }
    filter_input("##filter",filter);
    item_tooltip("%s",prefabs?"Filter prefab name or key":"Filter name, key, or folder");
    const bool reveal=selection!=listed_selection_[prefabs?1:0];
    const auto delete_entity=[&](uint32_t target) {
      if(pending_drafts()) notice_="Apply or discard inspector edits before deleting entities.";
      else if(edit([&](auto &error) {return scene_.delete_entity(target,error);})) {
        if(selected_==target) selected_=sdk::scene_end;
        else if(selected_!=sdk::scene_end && selected_>target) --selected_;
      }
    };
    uint32_t context_delete=sdk::scene_end,move_from=sdk::scene_end,move_to=sdk::scene_end;
    uint32_t reparent_child=sdk::scene_end,reparent_target=sdk::scene_end,folder_dialog=sdk::scene_end;
    // An entity dropped on a folder row, applied after the list like the other list edits.
    uint32_t folder_child=sdk::scene_end;std::string folder_target;
    const auto set_folder=[&](uint32_t target,const std::string &path)->bool {
      if(pending_drafts()) {notice_="Apply or discard inspector edits before moving entities to a folder.";return false;}
      return edit([&](auto &error) {return scene_.set_entity_group(target,path,error);});
    };

    const auto drop_entity=[&](uint32_t target,ImVec2 row_min,ImVec2 row_max,bool allow_reorder,bool allow_parent) {
      if(!ImGui::BeginDragDropTarget()) return;
      const auto flags=ImGuiDragDropFlags_AcceptBeforeDelivery|ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
      if(const auto *payload=ImGui::AcceptDragDropPayload("SCENE_OBJECT_INDEX",flags)) {
        if(payload->DataSize==sizeof(uint32_t)) {
          const uint32_t source=*static_cast<const uint32_t *>(payload->Data);
          if(source<scene_.objects().size() && source!=target && scene_.objects()[source].source==0) {
            const float middle=(row_min.y+row_max.y)*.5f;
            const float edge=std::min((row_max.y-row_min.y)*.25f,std::max(3.0f,ImGui::GetFrameHeight()*.22f));
            const float mouse_y=ImGui::GetIO().MousePos.y;
            const bool after=mouse_y>=middle;
            const bool source_can_reorder=allow_reorder && !scene_.objects()[source].prefab;
            const bool insertion_edge=!allow_parent || (source_can_reorder && (mouse_y<=row_min.y+edge || mouse_y>=row_max.y-edge));
            auto &draw=*ImGui::GetWindowDrawList();
            if(insertion_edge && source_can_reorder) {
              if(payload->Preview) {
                const float y=after?row_max.y:row_min.y;
                draw.AddLine({row_min.x+1,y},{row_max.x-1,y},ImGui::GetColorU32(ImGuiCol_DragDropTarget),2.0f);
              }
              if(payload->Delivery) {move_from=source;move_to=target+(after?1u:0u);}
            } else if(allow_parent) {
              if(payload->Preview) draw.AddRect(row_min,row_max,ImGui::GetColorU32(ImGuiCol_DragDropTarget),ImGui::GetStyle().FrameRounding,0,2.0f);
              if(payload->Delivery) {reparent_child=source;reparent_target=target;}
            }
          }
        }
      }
      ImGui::EndDragDropTarget();
    };
    const auto draw_list=[&] {
    std::vector<uint32_t> rows;
    for(uint32_t i=0;i<scene_.objects().size();++i) {
      const auto &entity=scene_.objects()[i];
      if(entity.prefab!=prefabs) continue;
      const std::string_view name=*entity.name?entity.name:entity.key;
      const std::string_view group=scene_.entity_group(i);
      const auto parent=filter.empty()?std::string_view{}:parent_key_for(i);
      if(!matches_filter(name,filter) && !matches_filter(entity.key,filter) && !matches_filter(group,filter) && !matches_filter(parent,filter)) continue;
      rows.push_back(i);
    }
    if(sort_by_name) std::stable_sort(rows.begin(),rows.end(),by_entity_name);

    if(parent_type) for(uint32_t row:rows) hierarchy.visible[row]=1;
    const auto move_neighbor=[&](uint32_t index,int direction) {
      if(direction<0) {for(uint32_t i=index;i>0;--i) if(!scene_.objects()[i-1].prefab && scene_.objects()[i-1].source==0) return i-1;}
      else for(uint32_t i=index+1;i<scene_.objects().size();++i) if(!scene_.objects()[i].prefab && scene_.objects()[i].source==0) return i;
      return sdk::scene_end;
    };

    const auto has_visible_children=[&](uint32_t object) {
      for(uint32_t child=hierarchy.first_child[object];child!=sdk::scene_end;child=hierarchy.next_sibling[child])
        if(hierarchy.visible[child]) return true;
      return false;
    };
    // The view follows the list: a prefab is shown alone, and an entity in its scene.
    const auto pick=[&](uint32_t i) {
      if(prefabs) show_prefab(i);
      else {selection=i;show_scene();}
    };
    const auto draw_entity_row=[&](uint32_t i,bool expandable)->bool {
      const auto &entity=scene_.objects()[i];
      const std::string_view name=*entity.name?entity.name:entity.key;
      std::string label(name);
      if(entity.source) label+=" [read-only]";
      if(*entity.base) label+=" [prefab]";
      const auto parent=parent_key_for(i);
      const bool nested_parent=parent_type && hierarchy.parent[i]!=sdk::scene_end && hierarchy.visible[hierarchy.parent[i]];
      if(!parent.empty() && !nested_parent) {label+=" -> ";label.append(parent.data(),parent.size());}
      bool expanded=false;
      ImVec2 row_min{},row_max{};
      if(expandable) {
        ImGuiTreeNodeFlags flags=ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_OpenOnArrow|ImGuiTreeNodeFlags_FramePadding;
        if(selection==i) flags|=ImGuiTreeNodeFlags_Selected;
        if(i==expand_parent_once_) ImGui::SetNextItemOpen(true,ImGuiCond_Always);
        expanded=disclosure_tree_row(entity.key,label,flags);
        if(i==expand_parent_once_) expand_parent_once_=sdk::scene_end;
        if(ImGui::IsItemClicked()) pick(i);
      } else {
        ImGui::PushID(entity.key);
        const float label_offset=parent_type?ImGui::GetTreeNodeToLabelSpacing():0.0f;
        if(literal_selectable("##object",label.c_str(),selection==i,label_offset)) pick(i);
      }
      row_min=ImGui::GetItemRectMin();row_max=ImGui::GetItemRectMax();
      if(parent.empty()) item_tooltip("%s%s%s%s\n%s",entity.key,entity.source?" · Read-only include":"",*entity.base?" · Prefab: ":"",entity.base,scene_.sources()[entity.source].path);
      else item_tooltip("%s%s%s%s\n%s\nParent: %.*s",entity.key,entity.source?" · Read-only include":"",*entity.base?" · Prefab: ":"",entity.base,scene_.sources()[entity.source].path,int(parent.size()),parent.data());
      if(!prefabs && writable_ && entity.source==0 && (!sort_entities_by_name_ || parent_type) && ImGui::BeginDragDropSource()) {
        ImGui::SetDragDropPayload("SCENE_OBJECT_INDEX",&i,sizeof(i));ImGui::TextUnformatted(label.c_str());ImGui::EndDragDropSource();
      }
      if(!prefabs) drop_entity(i,row_min,row_max,writable_ && !sort_entities_by_name_ && entity.source==0,writable_ && parent_type!=nullptr);
      if(!prefabs && ImGui::BeginPopupContextItem()) {
        if(ImGui::IsWindowAppearing()) selection=i;
        if(ImGui::MenuItem("Frame in viewport")) {pick(i);frame_requested_=true;reveal_requested_=true;}
        const uint32_t previous=move_neighbor(i,-1),next=move_neighbor(i,1);
        if(ImGui::MenuItem("Move earlier",nullptr,false,writable_ && entity.source==0 && !sort_entities_by_name_ && previous!=sdk::scene_end)) {move_from=i;move_to=previous;}
        if(ImGui::MenuItem("Move later",nullptr,false,writable_ && entity.source==0 && !sort_entities_by_name_ && next!=sdk::scene_end)) {move_from=i;move_to=next+1;}
        if(parent_type && ImGui::MenuItem("Move to root",nullptr,false,writable_ && entity.source==0)) {reparent_child=i;reparent_target=sdk::scene_end;}
        if(ImGui::MenuItem("Move to folder...",nullptr,false,writable_ && entity.source==0)) folder_dialog=i;
#ifndef __EMSCRIPTEN__
        if(ImGui::MenuItem("Rename...",nullptr,false,writable_)) {
          const auto source=fs::u8path(scene_.sources()[entity.source].path).lexically_normal().generic_u8string();
          rename_request_=SceneRenameTarget{source,entity.key,entity.prefab};
        }
#endif
        if(ImGui::MenuItem("Delete",nullptr,false,writable_ && entity.source==0)) context_delete=i;
        ImGui::EndPopup();
      }
      if(reveal && selection==i) ImGui::SetScrollHereY(.5f);
      if(!expandable) ImGui::PopID();
      return expanded;
    };

    const auto draw_hierarchy_branch=[&](auto &&self,uint32_t object)->void {
      if(object>=object_count || !hierarchy.visible[object] || hierarchy.visited[object]) return;
      hierarchy.visited[object]=1;
      const bool expanded=draw_entity_row(object,has_visible_children(object));
      if(expanded) {
        for(uint32_t child=hierarchy.first_child[object];child!=sdk::scene_end;child=hierarchy.next_sibling[child])
          if(hierarchy.visible[child]) self(self,child);
        ImGui::TreePop();
      }
    };

    if(rows.empty()) ImGui::TextDisabled("%s",filter.empty()?(prefabs?"No prefabs.":"No placed entities."):"No matching objects.");
    else if(!prefabs) {
      struct GroupFolder {std::string name,path;std::vector<GroupFolder> children;std::vector<uint32_t> entities;};
      GroupFolder root;
      const auto &list=parent_type?hierarchy.order:rows;
      for(uint32_t i:list) {
        if(parent_type) {
          if(!hierarchy.visible[i]) continue;
          const uint32_t parent=hierarchy.parent[i];
          if(parent!=sdk::scene_end && parent!=i && hierarchy.visible[parent]) continue;
        }
        std::string_view path=scene_.entity_group(i);
        if(path.empty()) {root.entities.push_back(i);continue;}
        GroupFolder *folder=&root;
        while(!path.empty()) {
          const size_t slash=path.find('/');const auto part=path.substr(0,slash);
          auto child=std::find_if(folder->children.begin(),folder->children.end(),[&](const GroupFolder &candidate) {return std::string_view(candidate.name)==part;});
          if(child==folder->children.end()) {
            std::string nested=folder->path.empty()?std::string(part):folder->path+"/"+std::string(part);
            folder->children.push_back({std::string(part),std::move(nested),{},{}});child=folder->children.end()-1;
          }
          folder=&*child;
          if(slash==path.npos) break;
          path.remove_prefix(slash+1);
        }
        folder->entities.push_back(i);
      }
      const auto draw_folder=[&](auto &&self,GroupFolder &folder)->void {
        for(uint32_t i:folder.entities) {
          if(parent_type) draw_hierarchy_branch(draw_hierarchy_branch,i);
          else draw_entity_row(i,false);
        }
        for(auto &child:folder.children) {
          const bool open=disclosure_tree_row(child.path.c_str(),child.name,ImGuiTreeNodeFlags_DefaultOpen|ImGuiTreeNodeFlags_SpanAvailWidth|ImGuiTreeNodeFlags_FramePadding);
          if(writable_ && ImGui::BeginDragDropTarget()) {
            if(const auto *payload=ImGui::AcceptDragDropPayload("SCENE_OBJECT_INDEX");payload && payload->DataSize==sizeof(uint32_t)) {
              std::memcpy(&folder_child,payload->Data,sizeof(folder_child));folder_target=child.path;
            }
            ImGui::EndDragDropTarget();
          }
          item_tooltip("Folder %s. Drop an entity here to move it into this folder.",child.path.c_str());
          if(open) {self(self,child);ImGui::TreePop();}
        }
      };
      draw_folder(draw_folder,root);
    } else for(uint32_t i:rows) draw_entity_row(i,false);
    if(context_delete!=sdk::scene_end) delete_entity(context_delete);
    if(folder_child<scene_.objects().size() && scene_.objects()[folder_child].source==0) set_folder(folder_child,folder_target);
    if(folder_dialog!=sdk::scene_end) {
      entity_group_key_=scene_.objects()[folder_dialog].key;
      const auto current=scene_.entity_group(folder_dialog);
      entity_group_draft_.assign(current.data(),current.size());entity_group_error_.clear();
      ImGui::OpenPopup("Move to folder");
    }
    if(ImGui::BeginPopup("Move to folder")) {
      uint32_t target=sdk::scene_end;
      for(uint32_t i=0;i<scene_.objects().size();++i) if(!scene_.objects()[i].prefab && entity_group_key_==scene_.objects()[i].key) {target=i;break;}
      if(target==sdk::scene_end) ImGui::CloseCurrentPopup();
      else {
        ImGui::Text("Folder for %s",*scene_.objects()[target].name?scene_.objects()[target].name:scene_.objects()[target].key);
        if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(ImGui::GetFontSize()*16);
        bool apply=ImGui::InputTextWithHint("##folder","Folder, use / to nest",&entity_group_draft_,ImGuiInputTextFlags_EnterReturnsTrue);
        if(ImGui::IsItemEdited()) entity_group_error_.clear();
        // Existing folders, so a typo never starts a second folder by accident.
        std::vector<std::string_view> folders;
        for(uint32_t i=0;i<scene_.objects().size();++i) if(const auto path=scene_.entity_group(i);!path.empty()) folders.push_back(path);
        std::sort(folders.begin(),folders.end());folders.erase(std::unique(folders.begin(),folders.end()),folders.end());
        for(const auto path:folders) {
          const std::string label(path);
          if(ImGui::Selectable(label.c_str(),std::string_view(entity_group_draft_)==path,ImGuiSelectableFlags_DontClosePopups)) {entity_group_draft_=label;apply=true;}
        }
        if(compact_button("Move")) apply=true;
        ImGui::SameLine();
        const bool clear=compact_button("No folder");
        ImGui::SameLine();
        if(compact_button("Cancel")) ImGui::CloseCurrentPopup();
        if(clear) {entity_group_draft_.clear();apply=true;}
        if(apply) {
          if(set_folder(target,entity_group_draft_)) ImGui::CloseCurrentPopup();
          else entity_group_error_=notice_;
        }
        if(!entity_group_error_.empty()) ImGui::TextWrapped("%s",entity_group_error_.c_str());
      }
      ImGui::EndPopup();
    }
    if(move_from!=sdk::scene_end && move_to!=sdk::scene_end) {
      std::string selected_key=selection<scene_.objects().size()?scene_.objects()[selection].key:"";
      if(edit([&](auto &error) {return scene_.move_entity(move_from,move_to,error);}))
        for(uint32_t i=0;i<scene_.objects().size();++i) if(!scene_.objects()[i].prefab && selected_key==scene_.objects()[i].key) {selection=i;break;}
    }
#ifndef __EMSCRIPTEN__
    if(reparent_child!=sdk::scene_end) reparent_entity(reparent_child,reparent_target);
#endif
    listed_selection_[prefabs?1:0]=selection;
  };
    const auto draw_inspector=[&] {
    if(selection>=scene_.objects().size() || scene_.objects()[selection].prefab!=prefabs) {
      ImGui::PushStyleColor(ImGuiCol_Text,ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
      ImGui::TextWrapped("%s",prefabs?"Click a prefab above to edit it, or add a new one.":"Click an entity to edit it, or add a new one.");
      ImGui::PopStyleColor();
      return;
    }
    const auto index=selection;ImGui::PushID(scene_.objects()[index].key);
    const bool restore_inspector_scroll=inspector_scroll_pending_ && inspector_scroll_prefab_==prefabs &&
      scene_.objects()[index].key==inspector_scroll_key_;
    const float restore_scroll_y=inspector_scroll_y_;inspector_scroll_pending_=false;
    const auto &entity=scene_.objects()[index];
    const auto &source=scene_.sources()[entity.source];
    const bool distinct_name=*entity.name && std::string_view(entity.name)!=entity.key;
    ImGui::TextUnformatted(*entity.name?entity.name:entity.key);
    ImGui::SameLine();
    std::string location=distinct_name?std::string("Key: ")+entity.key+" · "+source.path:std::string("· ")+source.path;
    if(entity.line) location+=" :"+std::to_string(entity.line);
    std::string shortened;
    const float actions_width=ImGui::CalcTextSize("...").x+ImGui::GetStyle().FramePadding.x*2+ImGui::GetStyle().ItemSpacing.x;
    ImGui::TextDisabled("%s",fit_text(location.c_str(),ImGui::GetContentRegionAvail().x-actions_width,shortened));
    item_tooltip("Key: %s · source: %s",entity.key,source.path);
    if(!writable_ || entity.source!=0) {toolbar_next("Read-only");ImGui::TextDisabled("Read-only");}
    toolbar_next("...");
    if(compact_button("...")) ImGui::OpenPopup("Selected object actions");
    item_tooltip("Object actions");
    ImGui::Separator();
    bool duplicate=false,remove=false;
    if(ImGui::BeginPopup("Selected object actions")) {
      ImGui::Text("%s: %s",prefabs?"Prefab":"Entity",scene_.objects()[index].key);
#ifndef __EMSCRIPTEN__
      draw_rename(index);
#endif
      if(!prefabs && writable_ && scene_.objects()[index].source==0) {
        duplicate=ImGui::MenuItem("Duplicate entity...");remove=ImGui::MenuItem("Delete entity");
      }
      ImGui::EndPopup();
    }
    if(duplicate) {object_key_.clear();action_error_.clear();ImGui::OpenPopup("Duplicate entity");}
    if(ImGui::BeginPopup("Duplicate entity")) {
      ImGui::Text("Duplicate: %s",scene_.objects()[index].key);
      if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
      const bool enter=ImGui::InputText("New key",&object_key_,ImGuiInputTextFlags_EnterReturnsTrue);
      if(ImGui::IsItemEdited()) action_error_.clear();
      const bool valid=!object_key_.empty() && object_key_.size()<sdk::string_field_size;ImGui::BeginDisabled(!valid);
      if((ImGui::Button("Create copy") || enter) && valid) {
        if(edit([&](auto &error) {return scene_.duplicate_entity(index,object_key_,error);})) {selected_=uint32_t(scene_.objects().size()-1);ImGui::CloseCurrentPopup();}
        else action_error_=notice_;
      }
      ImGui::EndDisabled();if(!action_error_.empty()) ImGui::TextWrapped("%s",action_error_.c_str());
      if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();ImGui::EndPopup();
    }
    if(remove) {
      delete_entity(index);
      ImGui::PopID();return;
    }
    if(selection==index) {
      draw_object(project.root(),documents,index);component_disclosure_=0;
      if(restore_inspector_scroll) ImGui::SetScrollY(restore_scroll_y);
      if(deferred_field_edit_) {
        auto deferred=std::move(*deferred_field_edit_);deferred_field_edit_.reset();
        const std::string_view value=deferred.value;
        if(!edit_scene_field(deferred.object,deferred.component,deferred.field,deferred.reset?nullptr:&value)) {
          const auto field=inline_fields_.find({deferred.object,deferred.component,deferred.field});
          if(field!=inline_fields_.end()) field->second.error=notice_;
        }
        ImGui::SetScrollY(deferred.scroll_y);
      }
    }
    ImGui::PopID();
    };
    split_pane(object_split_[prefabs?1:0],SplitOptions{"##object_splitter","Object navigation","Selected object properties",ImGui::GetFrameHeight()*2.5f,ImGui::GetFrameHeight()*4.0f,-1.0f},draw_list,draw_inspector);
  }
}
