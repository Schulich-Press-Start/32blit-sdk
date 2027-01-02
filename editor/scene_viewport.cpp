#include "scene_preview_internal.hpp"
#include "documents.hpp"
#include "scene_field_widgets.hpp"
#include "project.hpp"
#include "numeric_field.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <algorithm>

namespace editor {
  bool ScenePreview::show_solid_overlay() const {
    return (paint_mode() && map_->solid_brush) || shown_tile_property_ == "solid";
  }

  const sdk::TilesetDescriptor::Assignments *ScenePreview::shown_tile_property() const {
    const std::string_view name = show_solid_overlay() ? "solid" : std::string_view(shown_tile_property_);
    if(name.empty()) return nullptr;
    const auto found = map_->tile_properties.find(name);
    return found == map_->tile_properties.end() ? nullptr : &found->second;
  }

  bool ScenePreview::can_validate_route() const {
    const auto *map=tiles().map();
    return !map_only_ && map && !map->infinite && uint64_t(map->bounds.w)*map->bounds.h<=blit::MapCodecLimits::max_cells && map_->tile_properties.find("path")!=map_->tile_properties.end();
  }

  void ScenePreview::refresh_route() {
    const std::array<uint64_t, 3> revisions{revision_, map_->revision, map_->load_revision};
    if(route_revision_ == revisions) return;
    route_revision_ = revisions;
    route_cells_.clear();
    if(markers_dirty_) refresh_markers();

    const auto &map = *tiles().map();
    const auto &objects = scene_.objects();
    const auto endpoint = [&](std::string_view name, blit::Point &cell) -> const char * {
      const bool spawn = name == "spawn";
      const auto marker = std::find_if(markers_.begin(), markers_.end(), [&](const auto &marker) {
        return objects[marker.object].name == name;
      });
      if(marker == markers_.end())
        return spawn ? "No entity named 'spawn' with Transform2D." : "No entity named 'goal' with Transform2D.";
      if(sdk::centered_route_cell(map.bounds.w,map.bounds.h,map.cell_size(),marker->x-double(map.bounds.x)*map.projection.cell_width,marker->y-double(map.bounds.y)*map.projection.cell_height,cell))
        return nullptr;
      if(cell.x < 0)
        return spawn ? "'spawn' is outside the map." : "'goal' is outside the map.";
      return spawn ? "Center 'spawn' on its tile." : "Center 'goal' on its tile.";
    };
    blit::Point spawn{-1, -1}, goal{-1, -1};
    if(const auto *error = endpoint("spawn", spawn)) {
      route_issue_ = {error, spawn};
      return;
    }
    if(const auto *error = endpoint("goal", goal)) {
      route_issue_ = {error, goal};
      return;
    }
    const auto &property = map_->tile_properties.find("path")->second;
    route_issue_ = sdk::trace_route(map.bounds.w, map.bounds.h, spawn, goal, [&](blit::Point cell) {
      for(const auto &entry : map.layers) {
        const auto id=entry.second.tile_at({cell.x+map.bounds.x,cell.y+map.bounds.y});
        if(id && property.test(id)) return true;
      }
      return false;
    }, [&](blit::Point cell) {route_cells_.push_back({cell.x+map.bounds.x,cell.y+map.bounds.y});});
    if(route_issue_.message) route_cells_.clear();
    if(route_issue_.cell.x>=0 && route_issue_.cell.y>=0) {route_issue_.cell.x+=map.bounds.x;route_issue_.cell.y+=map.bounds.y;}
  }

  void ScenePreview::draw_viewport(const Project &project, ImGuiKey frame_key, ImGuiKey pan_key,
                                   Documents &documents) {
    for(auto &[path, document] : maps_.documents_)
      if(document->stroke_owner && document->stroke_owner != this) document->finish_stroke();
    const auto reload_view = [&] {
      if(map_only_ || !dirty(true)) discard_map(project);
      if(!map_only_) {
        const std::string selected = selected_ < scene_.objects().size() ? scene_.objects()[selected_].key : "";
        reload(project);
        if(!selected.empty()) selected_ = scene_.find_object(selected, false);
      }
      documents.reload_files();
    };
    ImGui::BeginDisabled(dirty(map_only_));
    if(compact_button("Reload")) reload_view();
    ImGui::EndDisabled();
    if(dirty(map_only_)) item_tooltip("Save or use File > Revert before reloading.");
    if(!ready(project)) return;
    if(prefab_shown()) {
      draw_prefab_view(project, frame_key, pan_key);
      return;
    }
    if(three_d()) {
#ifndef __EMSCRIPTEN__
      if(three_d_context_) draw_three_d(project, frame_key, pan_key, documents);
      else ImGui::TextWrapped("Native 3D rendering requires the editor's shared 3D preview context.");
#else
      frame_requested_ = false;
      ImGui::TextWrapped("3D scenes need the desktop editor for rendering and authoring. 2D scenes and maps remain editable in the browser.");
#endif
      return;
    }
    prepare_map(project);
    toolbar_next("Frame");
    const bool frame = !map_only_ && (compact_button("Frame") || std::exchange(frame_requested_, false));
    if(!map_only_) {
      item_tooltip("Frame Selection (%s)", ImGui::GetKeyName(frame_key));
      toolbar_next("Fit Screen");
    }
    const bool fit = compact_button(map_only_ ? "Fit Map" : "Fit Screen");
    toolbar_next("View options...");
    if(compact_button("View options...")) {
      ImGui::OpenPopup("Viewport options");
    }
    const auto work=ImGui::GetMainViewport()->WorkSize;
    ImGui::SetNextWindowSizeConstraints({std::min(work.x*.9f,ImGui::GetFontSize()*16),0},{std::min(work.x*.9f,ImGui::GetFontSize()*36),work.y*.8f});
    if(ImGui::BeginPopup("Viewport options")) {
      ImGui::Checkbox("Grid", &show_grid_);
      if(!map_only_) {
        const bool route_available = can_validate_route();
        ImGui::BeginDisabled(!route_available && !show_route_);
        ImGui::Checkbox("Validate Route", &show_route_);
        ImGui::EndDisabled();
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
          ImGui::SetTooltip("Trace from 'spawn' to 'goal' using the saved 'path' tile property on all layers.\nUses the current scene and tile edits without saving.");
        ImGui::Checkbox("Collision shapes", &show_collision_);
        item_tooltip("Show the BoxCollider2D of every entity, not only the selected one. View only.");
        ImGui::Checkbox("Snap", &snap_);
        ImGui::Checkbox("Play effects", &play_effects_);
        item_tooltip("Play the scene's particle emitters and VFX in the viewport, looping finite effects. View only.");
        ImGui::TextUnformatted("Grid px");ImGui::SameLine();
        numeric_edit<int>("##Grid px",sdk::FieldType::Int32,grid_size_,grid_size_,ImGui::GetFontSize()*5,1.0f,1,512);
        item_tooltip("Entity grid and snapping in world pixels. In Paint mode the grid follows the tileset.");
        ImGui::TextUnformatted("Guide size (pixels)");
        numeric_pair<int>("##Guide width","##Guide height",sdk::FieldType::Int32,screen_size_,1.0f,96,4096);
        ImGui::TextWrapped("View only · not saved to game. Game rendering settings are separate in File -> Project Rendering.");
      }
      ImGui::SeparatorText("Native tiles / image collections");
      if(tiles().map()) {
        if(ImGui::BeginCombo("Tileset",map_->tileset.empty()?"All native art":map_->tileset.c_str())) {
          for(const auto &binding:tiles().map()->tilesets) if(ImGui::Selectable(binding.source.c_str(),binding.source==map_->tileset)) {map_->preferred_tileset=binding.source;map_->loaded=false;}
          ImGui::EndCombo();
        }
        uint64_t count=UINT32_MAX;const auto first=tileset_first_ref();
        for(const auto &binding:tiles().map()->tilesets) if(binding.source==map_->tileset) count=binding.tile_count;
        if(const auto selected=tiles().draw_palette(first,count)) select_brush(*selected);
        if(compact_button("Eraser")) select_brush(0);
      }
      ImGui::SeparatorText("Show Tile Property");
      if(tiles().map()) {
        static const std::string solid_property = "solid";
        const auto *shown = shown_tile_property_ == "solid" || map_->tile_properties.count(shown_tile_property_)
          ? shown_tile_property_.c_str() : "";
        if(const auto selection = pick_string("Off", shown, [&](const auto &option) {
          option(solid_property);
          for(const auto &entry : map_->tile_properties)
            if(entry.first != "solid") option(entry.first);
        })) shown_tile_property_.assign(*selection);
        ImGui::TextDisabled("Checks all layers, including hidden ones.");
      } else ImGui::TextDisabled("No tile properties on this map.");
      ImGui::EndPopup();
    }
    const char *paint_hint = nullptr;
    if(tiles().map()) {
      toolbar_next("Paint: off");
      if(compact_button(map_->paint ? "Paint: on###paint" : "Paint: off###paint")) {
        finish_paint_stroke();
        map_->paint = !map_->paint;
        map_->paint_initialized = true;
        dragging_ = sdk::scene_end;
      }
      if(!map_->paint) {
        item_tooltip("%s", map_only_ ? "Turn on to paint tiles instead of panning." :
                                               "Turn on to paint tiles instead of moving entities.");
      } else {
        if(!map_->solid_brush && !paint_problem()) {
          const auto &layer = tiles().map()->layer_order[map_->layer];
          if(map_->terrain_brush) item_tooltip("Terrain %s -> %s", map_->terrain_brush->name.c_str(), layer.c_str());
          else if(map_->brush == 0) item_tooltip("Eraser -> %s", layer.c_str());
          else item_tooltip("Tile %llu -> %s",static_cast<unsigned long long>(map_->brush),layer.c_str());
        }
        using Override = sdk::SolidOverride;
        const std::pair<const char *, std::optional<Override>> brushes[] = {
          {"Tiles", std::nullopt}, {"Solid", Override::Solid}, {"Walkable", Override::Walkable},
          {"Inherit", Override::Inherit}
        };
        const char *label = map_->terrain_brush ? "Terrain" : "Tiles";
        for(const auto &[name, mode] : brushes) if(mode == map_->solid_brush && !map_->terrain_brush) label = name;
        toolbar_next("Tiles",ImGui::GetFontSize()*7);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 7);
        if(ImGui::BeginCombo("##map brush", label)) {
          for(const auto &[name, mode] : brushes)
            if(ImGui::Selectable(name, mode == map_->solid_brush && !map_->terrain_brush)) {
              finish_paint_stroke();
              map_->solid_brush = mode;
              map_->terrain_brush.reset();
              map_->terrain_error.clear();
            }
          for(const auto &set : map_->terrains) {
            ImGui::PushID(&set);
            if(ImGui::BeginMenu(set.name.c_str())) {
              if(color_chip_selectable("No terrain (transition eraser)", 0)) select_terrain_brush(set, 0);
              for(size_t color = 0; color < set.colors.size(); ++color) {
                ImGui::PushID(int(color));
                if(color_chip_selectable(set.colors[color].name.c_str(), rgb_color(terrain_rgb(set.colors[color].color, 0x3c3c3c))))
                  select_terrain_brush(set, static_cast<uint8_t>(color + 1));
                ImGui::PopID();
              }
              ImGui::EndMenu();
            }
            ImGui::PopID();
          }
          ImGui::EndCombo();
        }
        item_tooltip("Choose tile/solidity mode or a saved terrain set and color. Author terrain tags in Tilesets.");
        if(map_->terrain_brush) {
          const auto &set = *map_->terrain_brush;
          toolbar_next(set.name.c_str());
          ImGui::TextDisabled("%s / %s", set.name.c_str(), map_->terrain_color ? set.colors[map_->terrain_color - 1].name.c_str() : "No terrain");
        }
        draw_tool_bar();
        paint_hint = paint_problem();
      }
    }
    toolbar_next("Scene unsaved");
    const bool map_status = map_only_ || paint_mode();
    const size_t unapplied=map_status?0:pending_drafts();
    if(unapplied) ImGui::TextColored(ImVec4(0.95f,0.75f,0.30f,1.0f),"Scene · %zu unapplied · Save blocked",unapplied);
    else ImGui::TextDisabled("%s", map_status ? (tiles().map() ? (dirty(true) ? "Map unsaved" : "Map saved") : "Map unavailable") :
                                          (dirty(false) ? "Scene unsaved" : "Scene saved"));
    if(paint_mode()) {
      if(map_->solid_brush) ImGui::TextDisabled("Paint target: logical solidity (no tile layer required)");
      else if(map_->layer<tiles().map()->layer_order.size()) ImGui::TextWrapped("Paint target: %s",tiles().map()->layer_order[map_->layer].c_str());
    }
    if(paint_hint) ImGui::TextWrapped("%s", paint_hint);
    if(!map_->terrain_error.empty()) ImGui::TextWrapped("%s", map_->terrain_error.c_str());
    if(!map_->metadata_error.empty()) ImGui::TextWrapped("%s", map_->metadata_error.c_str());
    const ImVec2 canvas_min = ImGui::GetCursorScreenPos(), canvas_available = ImGui::GetContentRegionAvail();
    draw_canvas(project.root(), frame, fit, frame_key, pan_key);
    viewport_notices(canvas_min, {canvas_min.x + canvas_available.x, canvas_min.y + canvas_available.y},
                     {{map_->save_error, true}, {notice_, true}, {saved_notice(), false}});
  }
}
