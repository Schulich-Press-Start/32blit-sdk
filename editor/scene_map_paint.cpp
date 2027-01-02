#include "scene_preview_internal.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <climits>

namespace editor {
  void ScenePreview::select_brush(int64_t tile) {
    if(tile>=0 && uint64_t(tile)<=UINT32_MAX && tiles().has_tile(blit::TileRef(tile))) select_stamp(TileStamp::single(blit::TileRef(tile)));
  }

  blit::TileRef ScenePreview::tileset_first_ref() const {
    if(tiles().map()) for(const auto &set:tiles().map()->tilesets) if(set.source==map_->tileset) return set.first_ref;
    return 1;
  }
  void ScenePreview::select_tileset_stamp(const TileStamp &local) {
    auto stamp=local;const auto first=tileset_first_ref();
    for(auto &tile:stamp.tiles) if(tile) {const auto ref=uint64_t(tile)+first-1;if(ref>UINT32_MAX) {notice_="Tileset reference is outside this map's native range.";return;}tile=blit::TileRef(ref);}
    select_stamp(stamp);
  }
  void ScenePreview::select_tileset_terrain(const sdk::TerrainSet &local,uint8_t color,bool refresh) {
    auto set=local;const auto first=tileset_first_ref();
    for(auto &tile:set.tiles) tile.cell+=first-1;for(auto &entry:set.colors) if(entry.cell) entry.cell+=first-1;
    if(refresh) refresh_terrain_brush(set);else select_terrain_brush(set,color);
  }

  void ScenePreview::select_stamp(const TileStamp &stamp) {
    if(!tiles().map() || stamp.width <= 0 || stamp.height <= 0 || stamp.tiles.size() != size_t(stamp.width) * stamp.height ||
       std::any_of(stamp.tiles.begin(), stamp.tiles.end(), [&](blit::TileRef tile) { return !tiles().has_tile(tile); })) return;
    finish_paint_stroke();
    map_->stamp = stamp;
    map_->brush = stamp.at(0, 0);
    map_->solid_brush.reset();
    map_->terrain_brush.reset();
    map_->terrain_error.clear();
  }

  void ScenePreview::refresh_terrain_brush(const sdk::TerrainSet &set) {
    if(!tiles().map() || !map_->terrain_brush || map_->terrain_brush->name != set.name) return;
    finish_paint_stroke();
    map_->terrain_brush = set;
    if(map_->terrain_color > set.colors.size()) map_->terrain_color = 0;
    map_->terrain_error.clear();
  }

  void ScenePreview::select_terrain_brush(const sdk::TerrainSet &set, uint8_t color) {
    if(!tiles().map() || color > set.colors.size()) return;
    finish_paint_stroke();
    map_->terrain_brush = set;
    map_->terrain_color = color;
    map_->brush = -1;
    map_->solid_brush.reset();
    map_->terrain_error.clear();
  }

  int64_t ScenePreview::selected_brush() const { return tiles().map() ? map_->brush : -1; }

  void ScenePreview::map_history(bool redo) {
    finish_paint_stroke();
    auto &from = redo ? map_->redo : map_->undo;
    if(from.empty()) return;
    auto change = std::move(from.back());
    from.pop_back();
    auto &map = *tiles().map();
    if(change.restored) {
      tiles().exchange_map(change.restored->map, change.restored->solid);
      if(change.restored->sidecar_revision) std::swap(map_->sidecar.current, *change.restored->sidecar_revision);
      map_->layer = std::min(map_->layer, tiles().map()->layer_order.size() - 1);
    } else if(change.properties) {
      auto &layer=map.layers.at(map.layer_order[change.layer]);const auto current=LayerProperties::read(layer);change.properties->write(layer);change.properties=current;
    } else if(!change.cells.empty()) {
      if(change.solidity) {
        for(auto &cell:change.cells) {const auto point=key_cell(cell.cell);const auto value=tiles().solidity(point);tiles().set_solidity(point,cell.solidity);cell.solidity=value;}
      } else {
        auto &layer = map.layers.at(map.layer_order[change.layer]);
        for(auto &cell : change.cells) {
          const auto point=key_cell(cell.cell);const auto tile=layer.tile_at(point);const auto transform=layer.transform_at(point);const bool stored=layer.stores_cell(point);
          restore_cell(map,map.layer_order[change.layer],point,cell.tile,cell.transform,cell.stored);
          cell.tile=tile;cell.transform=transform;cell.stored=stored;
        }
      }
    } else if(change.solidity) {
      const auto point=key_cell(change.cell);const auto value=tiles().solidity(point);tiles().set_solidity(point,*change.solidity);*change.solidity=value;
    } else if(change.order) {
      std::swap(map.layers.at(map.layer_order[change.layer]).layer, *change.order);
    } else if(change.added_layer.empty()) {
      auto &layer = map.layers.at(map.layer_order[change.layer]);
      const auto point=key_cell(change.cell);const auto tile=layer.tile_at(point);const auto transform=layer.transform_at(point);
      if(!map.set_tile(map.layer_order[change.layer],point,change.tile,change.transform)) {map_->save_error="Could not restore a native cell.";return;}
      change.tile=tile;change.transform=transform;
    } else if(redo) {
      tiles().append_layer(change.added_layer);
      map_->layer = map.layer_order.size() - 1;
    } else {
      tiles().pop_layer();
      map_->layer = change.layer;
    }
    std::swap(map_->revision, change.revision);
    std::swap(map_->edit_file(change).current, change.file_revision);
    (redo ? map_->undo : map_->redo).push_back(std::move(change));
    map_->save_error.clear();
    tiles().invalidate();
  }

  const char *ScenePreview::paint_problem() const {
    const auto *map=tiles().map();if(!map) return "No native map is available.";
    if(!map_->writable) return "This map is read-only.";
    if(map_->solid_brush) return map_->sidecar_writable?nullptr:"The native map sidecar is not editable; check its path and contents.";
    if(map_->layer>=map->layer_order.size()) return "Choose a paint target in Layers.";
    const auto &layer=map->layers.at(map->layer_order[map_->layer]);
    if(layer.kind!=blit::MapLayerKind::Tile) return "Choose a tile layer, not an image / object / group layer, to paint.";
    for(const auto *current=&layer;current;) {
      if(current->locked) return "The paint layer or a parent group is locked.";
      current=current->parent>=0?&map->layers.at(map->layer_order[size_t(current->parent)]):nullptr;
    }
    if(!tiles().visible(map_->layer)) return "Show the target layer in Layers to paint.";
    if(map_->terrain_brush) {
      for(const auto &tile:map_->terrain_brush->tiles) if(!tiles().has_tile(tile.cell)) return "A terrain variant has no art in this map. Select a matching tileset.";
      return nullptr;
    }
    if(map_->brush<0 || std::any_of(map_->stamp.tiles.begin(),map_->stamp.tiles.end(),[&](blit::TileRef tile) {return !tiles().has_tile(tile);})) return "Pick a tile in Tilesets or View options, or right-click the map to copy one.";
    return nullptr;
  }

  std::optional<blit::Point> ScenePreview::paint_target(double x,double y) const {
    const auto *map=tiles().map();if(!map || !std::isfinite(x) || !std::isfinite(y)) return std::nullopt;
    auto world=blit::MapProjectionPoint{x,y};if(!map_->solid_brush) world=tiles().layer_local(map_->layer,world);
    const auto cell=map->projection.pick(world.x,world.y);
    return editable_cell(*map,cell)?std::optional<blit::Point>(cell):std::nullopt;
  }

  const char *ScenePreview::solid_brush_status(double x,double y) const {
    if(!map_->solid_brush) return nullptr;const auto point=paint_target(x,y);if(!point) return nullptr;
    switch(tiles().solidity(*point)) {
      case sdk::SolidOverride::Solid:return "Solid override";
      case sdk::SolidOverride::Walkable:return "Walkable override";
      default:return "Inherits native tile solidity";
    }
  }

  void ScenePreview::paint_cell(double x,double y) {if(const auto point=paint_target(x,y)) paint_at(*point);}

  void ScenePreview::paint_at(blit::Point point) {
    auto *map=tiles().map();if(!map || !editable_cell(*map,point) || paint_problem() || !owns_paint_stroke()) return;
    if(map_->solid_brush) {
      const auto previous=tiles().solidity(point);if(previous==*map_->solid_brush) return;
      map_->record_paint({cell_key(point),0,0,previous});tiles().set_solidity(point,*map_->solid_brush);return;
    }
    auto &layer=map->layers.at(map->layer_order[map_->layer]);
    if(map_->terrain_brush) {
      int64_t left=std::max(int64_t(point.x)-1,int64_t(INT32_MIN)),top=std::max(int64_t(point.y)-1,int64_t(INT32_MIN));
      int64_t right=std::min(int64_t(point.x)+1,int64_t(INT32_MAX)),bottom=std::min(int64_t(point.y)+1,int64_t(INT32_MAX));
      if(!map->infinite) {left=std::max(left,int64_t(map->bounds.x));top=std::max(top,int64_t(map->bounds.y));right=std::min(right,int64_t(map->bounds.x)+map->bounds.w-1);bottom=std::min(bottom,int64_t(map->bounds.y)+map->bounds.h-1);}
      const int width=int(right-left+1),height=int(bottom-top+1);
      std::array<blit::TileRef,9> refs{};std::array<uint8_t,9> transforms{};
      for(int y=0;y<height;++y) for(int x=0;x<width;++x) {const blit::Point p(int(left+x),int(top+y));refs[size_t(y)*width+x]=layer.tile_at(p);transforms[size_t(y)*width+x]=layer.transform_at(p);}
      std::array<sdk::TerrainPaintChange,9> changes;size_t count=0;const char *error=nullptr;sdk::TerrainPaintIssue issue;
      if(!sdk::plan_terrain_paint(*map_->terrain_brush,refs.data(),transforms.data(),width,height,int(point.x-left),int(point.y-top),map_->terrain_color,changes,count,error,&issue)) {
        map_->terrain_error="Terrain '"+map_->terrain_brush->name+"': "+(error?error:"Cannot plan terrain dab.");
        if(std::any_of(issue.colors.begin(),issue.colors.end(),[](uint8_t color) {return color!=0;})) map_->terrain_error+=" Required: "+describe_terrain_tags(*map_->terrain_brush,issue.colors)+". Assign the missing transition in Tilesets.";
        return;
      }
      std::array<MapDocument::CellEdit,9> previous{};size_t applied=0;
      for(;applied<count;++applied) {
        const auto &change=changes[applied];const blit::Point p(int(left+change.cell%width),int(top+change.cell/width));
        previous[applied]={cell_key(p),layer.tile_at(p),layer.transform_at(p),sdk::SolidOverride::Inherit,layer.stores_cell(p)};
        if(!map->set_tile(map->layer_order[map_->layer],p,change.tile,change.transform)) break;
      }
      if(applied!=count) {
        while(applied) {const auto &old=previous[--applied];restore_cell(*map,map->layer_order[map_->layer],key_cell(old.cell),old.tile,old.transform,old.stored);}
        map_->terrain_error="Terrain dab exceeds native cell / chunk limits. No cells from this dab were changed.";return;
      }
      for(size_t i=0;i<count;++i) map_->record_paint(previous[i]);
      map_->terrain_error.clear();return;
    }
    if(!map_->stroke_origin) map_->stroke_origin=point;
    int64_t ax=point.x,ay=point.y;stroke_anchor(map_->stamp,map_->stroke_origin->x,map_->stroke_origin->y,point.x,point.y,ax,ay);
    visit_map_stamp(*map,map_->stamp,{ax,ay},[&](blit::Point cell,blit::TileRef tile) {paint_tile(cell,tile);});
  }

  void ScenePreview::paint_tile(blit::Point point,blit::TileRef tile) {
    auto &map=*tiles().map();auto &layer=map.layers.at(map.layer_order[map_->layer]);
    const auto previous=layer.tile_at(point);const auto transform=layer.transform_at(point);if(previous==tile && !transform) return;
    const bool stored=layer.stores_cell(point);
    if(!map.set_tile(map.layer_order[map_->layer],point,tile,0)) {map_->terrain_error="Native cell / chunk limit reached. Reduce the painted area or remove unused chunks.";return;}
    map_->record_paint({cell_key(point),previous,transform,sdk::SolidOverride::Inherit,stored});
  }

  // Rectangle and fill commit as one undo step. Solidity and terrain brushes dab
  // every covered cell; tile brushes repeat the stamp across the area.
  void ScenePreview::paint_rectangle(int x0,int y0,int x1,int y1) {
    auto *map=tiles().map();if(!map || paint_problem()) return;begin_paint_stroke();
    try {visit_map_rectangle(*map,map_->stamp,{x0,y0},{x1,y1},[&](blit::Point cell,blit::TileRef tile) {
      if(!map_->terrain_error.empty()) return;if(map_->solid_brush || map_->terrain_brush) paint_at(cell);else paint_tile(cell,tile);
    });} catch(const std::exception &error) {map_->terrain_error=error.what();}
    finish_paint_stroke();
  }

  void ScenePreview::paint_fill(int x,int y) {
    auto *map=tiles().map();if(!map || paint_problem()) return;
    try {map_flood(*map,map->layers.at(map->layer_order[map_->layer]),{x,y},map_->stamp,map_->flood_region);}
    catch(const std::exception &error) {map_->terrain_error=error.what();return;}
    begin_paint_stroke();
    for(const auto &[cell,tile]:map_->flood_region) {if(!map_->terrain_error.empty()) break;if(map_->solid_brush || map_->terrain_brush) paint_at(cell);else paint_tile(cell,tile);}
    finish_paint_stroke();
  }

  void ScenePreview::tool_shortcuts() {
    using Tool=MapDocument::Tool;const auto &io=ImGui::GetIO();
    if(!paint_mode() || io.WantTextInput || io.KeyCtrl) return;
    for(const auto &[key,tool]:{std::pair{ImGuiKey_B,Tool::Pencil},std::pair{ImGuiKey_R,Tool::Rectangle},std::pair{ImGuiKey_G,Tool::Fill}})
      if(ImGui::IsKeyPressed(key,false)) {finish_paint_stroke();map_->tool=tool;map_->drag_start.reset();}
    if(ImGui::IsKeyPressed(ImGuiKey_E,false)) select_brush(0);
  }

  void ScenePreview::paint_input(bool hovered,bool painting,bool active,bool released,double x,double y) {
    using Tool=MapDocument::Tool;const auto point=paint_target(x,y);
    if(hovered && active && point && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) map_->pick_start=std::make_pair(point->x,point->y);
    if(map_->pick_start && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {if(hovered && point) pick_stamp(map_->pick_start->first,map_->pick_start->second,point->x,point->y);map_->pick_start.reset();}
    if(!painting || (!ImGui::IsMouseDown(ImGuiMouseButton_Right) && !ImGui::IsMouseReleased(ImGuiMouseButton_Right))) map_->pick_start.reset();
    if(hovered && point && !paint_problem() && !map_->pick_start) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);const bool pressed=active && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
      switch(map_->tool) {
        case Tool::Pencil:if(pressed) begin_paint_stroke();if(owns_paint_stroke()) drag_paint(x,y,true);break;
        case Tool::Rectangle:if(pressed) map_->drag_start=std::make_pair(point->x,point->y);if(map_->drag_start && released) {paint_rectangle(map_->drag_start->first,map_->drag_start->second,point->x,point->y);map_->drag_start.reset();}break;
        case Tool::Fill:if(pressed) paint_fill(point->x,point->y);break;
      }
      if(const auto *status=solid_brush_status(x,y)) ImGui::SetTooltip("%s",status);
    } else if(owns_paint_stroke()) map_->stroke_last.reset();
    if(!painting || (!ImGui::IsMouseDown(ImGuiMouseButton_Left) && !released)) map_->drag_start.reset();
  }

  void ScenePreview::draw_tool_bar() {
    using Tool = MapDocument::Tool;
    struct Choice { const char *label, *tip; Tool tool; };
    static constexpr Choice choices[] = {
      {"Pencil", "Pencil (B): click or drag to paint the brush.", Tool::Pencil},
      {"Rect", "Rectangle (R): drag to fill an area with the brush.", Tool::Rectangle},
      {"Fill", "Fill (G): fill the connected area of matching tiles on the target layer.", Tool::Fill},
    };
    const auto highlight = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    for(const auto &choice : choices) {
      toolbar_next(choice.label);
      const bool active = map_->tool == choice.tool;
      if(active) ImGui::PushStyleColor(ImGuiCol_Button, highlight);
      if(compact_button(choice.label)) {
        finish_paint_stroke();
        map_->tool = choice.tool;
        map_->drag_start.reset();
      }
      if(active) ImGui::PopStyleColor();
      item_tooltip("%s\nRight-click the map to pick a tile; right-drag to pick a stamp.", choice.tip);
    }
    if(map_->solid_brush || map_->terrain_brush || map_->brush < 0) return;
    const auto &stamp = map_->stamp;
    const float height = ImGui::GetFrameHeight(), cell = height / std::max(stamp.width, stamp.height);
    toolbar_next("",height);
    const auto origin = ImGui::GetCursorScreenPos();
    ImGui::Dummy({std::max(cell * stamp.width, height), height});
    auto &draw = *ImGui::GetWindowDrawList();
    draw.AddRectFilled(origin, {origin.x + cell * stamp.width, origin.y + cell * stamp.height}, ImGui::GetColorU32(ImGuiCol_FrameBg));
    for(int y = 0; y < stamp.height; ++y)
      for(int x = 0; x < stamp.width; ++x) {
        const ImVec2 a(origin.x + x * cell, origin.y + y * cell), b(a.x + cell, a.y + cell);
        if(const auto tile = stamp.at(x, y)) tiles().draw_tile(draw, tile, a, b);
        else draw.AddLine(a, b, IM_COL32(230, 90, 80, 255));
      }
    if(stamp.is_single()) item_tooltip(stamp.at(0,0)?"Brush: native tile %u":"Brush: eraser",stamp.at(0,0));
    else item_tooltip("Brush: %d x %d stamp", stamp.width, stamp.height);
  }

  void ScenePreview::draw_brush_preview(ImDrawList &draw,ImVec2 top,ImVec2 bottom,double x,double y) {
    const auto *map=tiles().map();const auto point=paint_target(x,y);if(!map || !point) return;
    const auto shift=map_->solid_brush?blit::MapProjectionPoint{}:tiles().layer_local(map_->layer,{});
    const auto polygon=[&](blit::Point cell,ImU32 fill,ImU32 edge) {
      std::array<blit::MapProjectionPoint,6> vertices;const auto count=map->projection.cell_polygon(cell,vertices);ImVec2 points[6];
      for(unsigned i=0;i<count;++i) points[i]=view_.to_screen(vertices[i].x-shift.x,vertices[i].y-shift.y);
      if(fill) draw.AddConvexPolyFilled(points,int(count),fill);draw.AddPolyline(points,int(count),edge,ImDrawFlags_Closed,1.5f);
    };
    const auto ghost=[&](blit::Point cell,blit::TileRef tile) {if(tile) tiles().draw_tile_at(draw,tile,cell,top,bottom,view_.x+shift.x,view_.y+shift.y,view_.scale(),IM_COL32(255,255,255,170));polygon(cell,tile?0:IM_COL32(230,90,80,70),IM_COL32_WHITE);};
    draw.PushClipRect(top,bottom,true);
    if(map_->drag_start || map_->pick_start) {
      const auto start=map_->pick_start?*map_->pick_start:*map_->drag_start;
      const uint64_t width=uint64_t(std::abs(int64_t(point->x)-start.first))+1,height=uint64_t(std::abs(int64_t(point->y)-start.second))+1;
      if(width<=4096/height) visit_map_rectangle(*map,map_->stamp,{start.first,start.second},*point,[&](blit::Point cell,blit::TileRef tile) {if(map_->pick_start || map_->solid_brush || map_->terrain_brush) polygon(cell,IM_COL32(90,200,255,50),IM_COL32_WHITE);else ghost(cell,tile);});
      else {polygon({start.first,start.second},0,IM_COL32_WHITE);polygon(*point,0,IM_COL32_WHITE);}
    } else if(map_->solid_brush || map_->terrain_brush) polygon(*point,IM_COL32(255,164,57,90),IM_COL32_WHITE);
    else if(map_->brush>=0) {
      int64_t ax=point->x,ay=point->y;if(owns_paint_stroke() && map_->stroke_origin) stroke_anchor(map_->stamp,map_->stroke_origin->x,map_->stroke_origin->y,point->x,point->y,ax,ay);
      visit_map_stamp(*map,map_->stamp,{ax,ay},ghost);
    }
    draw.PopClipRect();
  }

  void ScenePreview::pick_stamp(int x0,int y0,int x1,int y1) {
    const auto *map=tiles().map();if(!map || map_->layer>=map->layer_order.size()) return;
    try {
      auto stamp=map_stamp(*map,map->layers.at(map->layer_order[map_->layer]),{x0,y0},{x1,y1});
      if(stamp.is_single() && !stamp.at(0,0)) {
        int32_t front=INT32_MAX;blit::TileRef picked=0;
        for(size_t i=map->layer_order.size();i-- >0;) {const auto &layer=map->layers.at(map->layer_order[i]);const auto tile=layer.tile_at({x0,y0});if(tile && tiles().visible(i) && layer.layer<=front) {front=layer.layer;picked=tile;}}
        stamp=TileStamp::single(picked);
      }
      select_stamp(stamp);
    } catch(const std::exception &error) {map_->terrain_error=error.what();}
  }

  void ScenePreview::begin_paint_stroke() {finish_paint_stroke();map_->terrain_error.clear();map_->stroke_owner=this;touch_paint_stroke();}

  void ScenePreview::finish_paint_stroke() { map_->finish_stroke(); }
  bool ScenePreview::owns_paint_stroke() const { return map_->stroke_owner == this; }
  void ScenePreview::touch_paint_stroke() {
    if(owns_paint_stroke()) map_->stroke_frame = ImGui::GetFrameCount();
  }

  void ScenePreview::drag_paint(double x,double y,bool connected) {
    if(!owns_paint_stroke()) return;const auto point=paint_target(x,y);
    if(!connected || !point) map_->stroke_last.reset();if(!point) return;
    if(map_->stroke_last && point->x==map_->stroke_last->x && point->y==map_->stroke_last->y) return;
    auto previous=map_->stroke_last.value_or(*point);
    const int64_t dx=std::abs(int64_t(point->x)-previous.x),dy=-std::abs(int64_t(point->y)-previous.y);
    if(std::max(dx,-dy)>65536) {map_->terrain_error="Pointer jump exceeds the stroke limit. Release and start a new stroke.";finish_paint_stroke();return;}
    const int sx=previous.x<point->x?1:-1,sy=previous.y<point->y?1:-1;int64_t error=dx+dy;
    for(;;) {
      paint_at(previous);if(!map_->terrain_error.empty()) {finish_paint_stroke();return;}
      if(previous.x==point->x && previous.y==point->y) break;
      const auto twice=2*error;if(twice>=dy) {error+=dy;previous.x+=sx;}if(twice<=dx) {error+=dx;previous.y+=sy;}
    }
    map_->stroke_last=*point;
  }
}
