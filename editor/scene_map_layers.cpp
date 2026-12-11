#include "scene_preview_internal.hpp"
#include "project.hpp"
#include "numeric_field.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>

namespace editor {
  void ScenePreview::refresh_layers(const Project &project) {
    finish_paint_stroke();map_->loaded=true;++map_->load_revision;
    map_->tileset.clear();map_->metadata_error.clear();map_->tile_properties.clear();map_->terrains.clear();map_->sidecar_writable=false;
    const auto path=scene_path(project.root(),map_->path.generic_u8string());
    map_->writable=!path.empty() && path==project.root()/map_->path;
    if(path.empty()) {if(map_only_) map_->metadata_error="Native map file is missing or outside this project.";return;}
    tiles().load(renderer_,project.root(),map_->path.generic_u8string());
    if(!tiles().map()) return;
    map_->tile_properties=tiles().properties();
    const auto sidecar=map_->sidecar_path();std::string sidecar_text;
    const auto sidecar_file=scene_path(project.root(),sidecar.generic_u8string());
    try {
      if(read_text(sidecar_file,sidecar_text,map_sidecar_limit)) {
        const auto association=nlohmann::json::parse(sidecar_text);
        if(!map_->sidecar_original) {
          map_->sidecar_original=sidecar_text;
        } else if(sidecar_text!=*map_->sidecar_original) throw std::runtime_error("Map sidecar changed on disk; reload before editing overrides.");
        map_->sidecar_writable=sidecar_file==project.root()/sidecar;
        if(association.contains("tileset")) map_->tileset=association.at("tileset").get<std::string>();
      }
      if(!map_->preferred_tileset.empty() && std::any_of(tiles().map()->tilesets.begin(),tiles().map()->tilesets.end(),[&](const auto &binding) {return binding.source==map_->preferred_tileset;})) map_->tileset=map_->preferred_tileset;
      if(map_->tileset.empty() && !tiles().map()->tilesets.empty()) map_->tileset=tiles().map()->tilesets.front().source;
      if(!map_->tileset.empty()) {
        std::string text;if(read_text(scene_path(project.root(),map_->tileset),text,map_sidecar_limit)) {
          sdk::TilesetDescriptor descriptor;
          if(const auto error=sdk::read_tileset_descriptor(nlohmann::json::parse(text),descriptor)) throw std::runtime_error(error);
          map_->terrains=std::move(descriptor.terrains);
          blit::TileRef first=1;for(const auto &set:tiles().map()->tilesets) if(set.source==map_->tileset) first=set.first_ref;
          if(first!=1) for(auto &terrain:map_->terrains) {for(auto &tile:terrain.tiles) tile.cell+=first-1;for(auto &color:terrain.colors) if(color.cell) color.cell+=first-1;}
        }
      }
    } catch(const std::exception &error) {map_->metadata_error=error.what();}
    if(map_->brush>=0 && !tiles().has_tile(blit::TileRef(map_->brush))) map_->brush=-1;
    if(map_->terrain_brush) {
      const auto found=std::find_if(map_->terrains.begin(),map_->terrains.end(),[&](const auto &set) {return set.name==map_->terrain_brush->name;});
      if(found!=map_->terrains.end() && map_->terrain_color<=found->colors.size()) map_->terrain_brush=*found;
      else {map_->terrain_brush.reset();map_->terrain_error="The selected terrain set changed. Select its brush again.";}
    }
  }

  void ScenePreview::draw_layers(const Project &project) {
    prepare_map(project);
    const char *map_label=map_->display_path.c_str()+(map_->display_path.find_last_of('/')+1);
    ImGui::TextUnformatted(map_label);ImGui::SetItemTooltip("Map: %s",map_->display_path.c_str());
    ImGui::SameLine();ImGui::TextDisabled("%s",dirty(true)?"Unsaved":"Saved");
    if(!map_only_) {ImGui::SameLine();if(ImGui::Checkbox("Entities",&show_entities_)) dragging_=sdk::scene_end;ImGui::SetItemTooltip("Show entities on the map.");}
    auto *map=tiles().map();if(!map) {ImGui::TextWrapped("%s",tiles().error().empty()?"No native map for this scene.":tiles().error().c_str());return;}
    if(!tiles().data().diagnostics.empty()) {
      if(ImGui::TreeNodeEx("Native map diagnostics",0,"%zu native asset diagnostics",tiles().data().diagnostics.size())) {
        for(const auto &message:tiles().data().diagnostics) ImGui::TextWrapped("%s",message.c_str());ImGui::TreePop();
      }
    }
    if(*map_->path.begin()=="generated") {ImGui::TextWrapped("Generated native · edits block reimport");ImGui::SetItemTooltip("Intentional native edits are protected: reimport refuses modified outputs. Keep the Tiled source, or use Project Files Copy / Paste for a deliberate native fork and its dependencies. No Tiled roundtrip.");}
    if(!map_->layer_error.empty()) ImGui::TextWrapped("%s",map_->layer_error.c_str());
    const auto previous=map_->layer;
    const auto &style=ImGui::GetStyle();
    const float rows=std::max(1.0f,static_cast<float>(std::min<size_t>(map->layer_order.size(),7)));
    const float row_height=ImGui::GetFrameHeight();
    const float list_content=ImGui::GetFrameHeightWithSpacing()+rows*(row_height+style.ItemSpacing.y)+
                             style.ItemSpacing.y+2*style.WindowPadding.y+2*style.ChildBorderSize;
    const auto draw_list=[&] {
      ImGui::TextUnformatted("Map layers");
      const char *paint_layer=map_->solid_brush?"Logical solidity":map_->layer<map->layer_order.size()?map->layer_order[map_->layer].c_str():"Choose a tile layer";
      const std::string paint_label=std::string("· Paint: ")+paint_layer;
      toolbar_next(paint_label.c_str());
      ImGui::TextDisabled("%s",paint_label.c_str());
      toolbar_next("+ Layer");
      ImGui::BeginDisabled(!map_->writable);
      if(compact_button("+ Layer")) {map_->new_layer.clear();map_->layer_error.clear();ImGui::OpenPopup("New map layer");}
      ImGui::SetItemTooltip("Add a tile layer.");
      ImGui::EndDisabled();
      if(ImGui::BeginPopup("New map layer")) {
        if(ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        const bool enter=ImGui::InputText("Layer name",&map_->new_layer,ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::BeginDisabled(map_->new_layer.empty());
        if((ImGui::Button("Create") || enter) && !map_->new_layer.empty()) {
          try {tiles().append_layer(map_->new_layer);map_->record_edit({map_->layer,0,0,0,0,map_->new_layer});map_->layer=map->layer_order.size()-1;ImGui::CloseCurrentPopup();}
          catch(const std::exception &error) {map_->layer_error=error.what();}
        }
        ImGui::EndDisabled();
        if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
        if(!map_->layer_error.empty()) ImGui::TextWrapped("%s",map_->layer_error.c_str());
        ImGui::EndPopup();
      }
      if(map->layer_order.empty()) ImGui::TextDisabled("No map layers.");
      else tiles().draw_layers(map_->layer);
      if(map_->layer!=previous) finish_paint_stroke();
    };
    const auto draw_properties=[&] {
      ImGui::TextUnformatted("Layer properties");
      if(map_->layer>=map->layer_order.size()) {
        wrapped_hint("Select a map layer to edit its properties.");
        return;
      }
    auto &layer=map->layers.at(map->layer_order[map_->layer]);
    wrapped_hint("%s · %s · %s",layer.name.empty()?map->layer_order[map_->layer].c_str():layer.name.c_str(),layer.kind==blit::MapLayerKind::Tile?"Tile":layer.kind==blit::MapLayerKind::Image?"Image":layer.kind==blit::MapLayerKind::Object?"Object":"Group",map_->writable?"Editable native map":"Read-only source");
    ImGui::BeginDisabled(!map_->writable);
    // Numeric boxes edit the layer that was showing when their typing began, so switching layers mid-edit cannot send a
    // value to a different layer. Ownership moves only while no box holds unapplied text.
    const bool typing=numeric_pending("##Order")||numeric_pending("##Opacity")||numeric_pending("##Offset X")||
                      numeric_pending("##Offset Y")||numeric_pending("##Parallax X")||numeric_pending("##Parallax Y");
    if(!typing) map_->number_owner=map_->layer;
    const size_t owner=std::min(map_->number_owner,map->layer_order.size()-1);
    auto &target=map->layers.at(map->layer_order[owner]);
    const auto props=LayerProperties::read(target);
    // Every discrete property change is one Undo step. The mutator runs on the owning layer's current state.
    const auto edit=[&](const auto &mutate) {
      auto next=LayerProperties::read(target);
      const auto before=next;
      mutate(next);
      if(next==before) return;
      MapDocument::TileEdit undo{owner,0,0,0};undo.properties=before;map_->record_edit(std::move(undo));
      next.write(target);tiles().invalidate();
    };
    ImGui::TextUnformatted("Order");
    int32_t order_next=target.layer;
    if(numeric_edit<int32_t>("##Order",sdk::FieldType::Int32,int32_t(target.layer),order_next) && order_next!=target.layer) {
      map_->record_edit({owner,0,0,0,0,{},target.layer});target.layer=order_next;tiles().invalidate();
    }
    bool visible=props.visible;
    if(ImGui::Checkbox("Authored visible",&visible)) edit([&](LayerProperties &p) {p.visible=visible;});
    bool locked=props.locked;
    if(ImGui::Checkbox("Locked for painting",&locked)) edit([&](LayerProperties &p) {p.locked=locked;});
    ImGui::TextUnformatted("Opacity");
    float opacity=props.opacity;
    if(numeric_edit<float>("##Opacity",sdk::FieldType::Float,props.opacity,opacity,-1.0f,0.01f,0.0,1.0)) edit([&](LayerProperties &p) {p.opacity=opacity;});
    ImGui::TextUnformatted("Offset XY (projected px)");
    float offset[]{props.offset.x,props.offset.y};
    if(numeric_pair<float>("##Offset X","##Offset Y",sdk::FieldType::Float,offset,0.5f)) edit([&](LayerProperties &p) {p.offset=blit::Vec2(offset[0],offset[1]);});
    ImGui::TextUnformatted("Parallax XY");
    float parallax[]{props.parallax.x,props.parallax.y};
    if(numeric_pair<float>("##Parallax X","##Parallax Y",sdk::FieldType::Float,parallax,0.01f)) edit([&](LayerProperties &p) {p.parallax=blit::Vec2(parallax[0],parallax[1]);});
    ImGui::TextUnformatted("Tint / alpha");
    // Apply commits the colour as one Undo step; Cancel, Escape, or clicking away discards the draft.
    float rgba[]{float(props.tint>>24)/255,float((props.tint>>16)&255)/255,float((props.tint>>8)&255)/255,float(props.tint&255)/255};
    if(color_edit_button("##Tint / alpha",rgba)) edit([&](LayerProperties &p) {p.tint=(uint32_t(std::lround(rgba[0]*255))<<24)|(uint32_t(std::lround(rgba[1]*255))<<16)|(uint32_t(std::lround(rgba[2]*255))<<8)|uint32_t(std::lround(rgba[3]*255));});
    ImGui::TextUnformatted("Blend");ImGui::SetNextItemWidth(-FLT_MIN);
    if(ImGui::BeginCombo("##Blend",props.blend.c_str())) {
      for(const auto *name:{"normal","add","multiply","screen","overlay","darken","lighten","color-dodge","color-burn","hard-light","soft-light","difference","exclusion"}) if(ImGui::Selectable(name,props.blend==name)) edit([&](LayerProperties &p) {p.blend=name;});
      ImGui::EndCombo();
    }
    ImGui::TextWrapped("Numbers commit on Enter or focus loss. Each committed change is one Undo step.");
    ImGui::EndDisabled();
    if(ImGui::TreeNode("Advanced / retained source metadata")) {ImGui::TextWrapped("%s",layer.metadata.empty()?"No layer metadata.":layer.metadata.c_str());ImGui::TreePop();}
    };
    split_pane(layer_split_,SplitOptions{"##layer_splitter","Map layers","Layer properties",list_content,ImGui::GetFrameHeight()*4.0f,list_content},draw_list,draw_properties);
  }
}
