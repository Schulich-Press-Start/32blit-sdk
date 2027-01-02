#include "tile_preview.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <cstring>
#include <cstdio>
#include "project_file_publication.hpp"
#include "project_paths.hpp"
#include "toolbar.hpp"

namespace editor {
  namespace {
    std::vector<uint8_t> read_asset(const std::filesystem::path &path,size_t limit=blit::MapCodecLimits::max_bytes) {
      std::vector<uint8_t> bytes;
      if(!read_file_limited(path,limit,bytes)) bytes.clear();
      return bytes;
    }
  }

  void TilePreview::load(SDL_Renderer *renderer,const std::filesystem::path &root,const std::string &name) {
    error_.clear();
    try {
      const auto resolve=[&](std::string_view name) {
        const auto path=resolve_project_file(root,checked_relative_path(name),true);
        if(path.empty()) throw std::runtime_error("Native map dependency is outside the project: "+std::string(name));
        return path;
      };
      std::vector<Page> pages;
      std::vector<uint8_t> original;
      sdk::NativeMapReader reader;
      reader.read_text=[&](std::string_view path,size_t limit) {
        std::string text;
        if(!read_file_limited(resolve(path),limit,text)) throw std::runtime_error("Cannot read native map dependency within its bounded size: "+std::string(path));
        if(path==name && !map()) original.assign(text.begin(),text.end());
        return text;
      };
      reader.exists=[&](std::string_view path) {std::error_code error;return std::filesystem::is_regular_file(root/std::filesystem::u8path(path),error);};
      reader.image_size=[&](std::string_view path,int key) {
        Page page;const auto bytes=read_asset(resolve(path));
        if(const auto error=page.pixels.decode(bytes);!error.empty()) throw std::runtime_error(std::string(path)+": "+error);
        if(key>=0) for(size_t i=0,n=size_t(page.pixels.width)*page.pixels.height;i<n;++i) {
          auto *pixel=page.pixels.pixels.get()+i*4;
          if((int(pixel[0])<<16|int(pixel[1])<<8|pixel[2])==key) pixel[3]=0;
        }
        page.surface=std::make_unique<blit::Surface>(page.pixels.pixels.get(),blit::PixelFormat::RGBA,blit::Size(page.pixels.width,page.pixels.height));
        if(const auto error=page.image.load_rgba(renderer,page.pixels.pixels.get(),page.pixels.width,page.pixels.height);!error.empty()) throw std::runtime_error(error);
        const blit::Size size(page.pixels.width,page.pixels.height);pages.push_back(std::move(page));return size;
      };
      auto prepared=sdk::prepare_native_map(name,reader);
      auto candidate=std::make_shared<sdk::NativeMapAsset>();
      static_cast<sdk::NativeMapData &>(*candidate)=std::move(prepared);
      const auto cell_size=candidate->map->cell_size();const auto overhang=candidate->map->art_overhang;
      const bool preserve=map()!=nullptr;
      for(auto &page:pages) candidate->prepared_pages.push_back(page.surface.get());
      for(const auto &[ref,art]:candidate->tiles) candidate->prepared_tiles.push_back({pages.at(art.page).surface.get(),art.source,art.offset,art.draw_size,ref,art.box_size});
      std::vector<blit::TileRef> known(candidate->known_tiles.begin(),candidate->known_tiles.end());
      std::vector<uint8_t> visible;
      if(!preserve) for(const auto &key:candidate->map->layer_order) visible.push_back(candidate->map->layers.at(key).visible);
      struct MapRollback {
        sdk::NativeMapAsset &previous,&candidate;bool active;
        ~MapRollback() {if(active) previous.map=std::move(candidate.map);}
      } rollback{*asset_,*candidate,preserve};
      if(preserve) candidate->map=std::move(asset_->map);
      auto layers=sdk::prepare_map_layers(*candidate->map);
      sdk::MapCompositor compositor;compositor.prepare(candidate);
      retired_.reserve(retired_.size()+pages_.size());
      // Geometry changes last: set_cell_size itself commits only after preparing all caches.
      if(preserve) {
        if(candidate->map->tilesets.empty() && candidate->map->cell_size()!=cell_size && !candidate->map->set_cell_size(cell_size))
          throw std::runtime_error("Updated tileset cell size cannot represent the current native map coordinates.");
        candidate->map->art_overhang=overhang;
        candidate->solid_overrides=std::move(asset_->solid_overrides);
      } else {original_=std::make_shared<const std::vector<uint8_t>>(std::move(original));visible_=std::move(visible);}
      for(size_t i=0;i<layers.size() && i<layers_.size() && i<visible_.size();++i) if(layers[i].visible && !layers_[i].visible) visible_[i]=1;
      rollback.active=false;
      for(auto &page:pages_) retired_.push_back(std::move(page.image));
      pages_=std::move(pages);asset_=std::move(candidate);layers_=std::move(layers);compositor_=std::move(compositor);known_refs_=std::move(known);
      ++generation_;
    } catch(const sdk::NativeMapError &error) {error_=error.path+": "+error.what();}
      catch(const std::exception &error) {error_=error.what();}
  }

  void TilePreview::retire_images(std::vector<PreviewImage> &retired) {
    for(auto &page:pages_) if(page.image.texture) retired.push_back(std::move(page.image));
    if(composite_image_.texture) retired.push_back(std::move(composite_image_));
    for(auto &image:retired_) if(image.texture) retired.push_back(std::move(image));
    retired_.clear();
  }
  void TilePreview::invalidate() {
    if(map()) {
      auto layers=sdk::prepare_map_layers(*map());
      for(size_t i=0;i<layers.size() && i<layers_.size() && i<visible_.size();++i) if(layers[i].visible && !layers_[i].visible) visible_[i]=1;
      layers_=std::move(layers);compositor_.prepare(asset_);
    }
    ++generation_;
  }
  blit::MapProjectionPoint TilePreview::layer_local(size_t layer,blit::MapProjectionPoint world) const {
    if(layer>=layers_.size()) return world;
    const auto local=layers_[layer].viewport(view_,asset_->parallax_origin);
    return {world.x+local.x-view_.x,world.y+local.y-view_.y};
  }
  bool TilePreview::visible(size_t layer) const {
    if(layer>=visible_.size() || !visible_[layer] || layer>=layers_.size() || !layers_[layer].visible) return false;
    for(auto parent=map()->layers.at(map()->layer_order[layer]).parent;parent>=0;parent=map()->layers.at(map()->layer_order[size_t(parent)]).parent)
      if(size_t(parent)>=visible_.size() || !visible_[size_t(parent)]) return false;
    return true;
  }
  sdk::SolidOverride TilePreview::solidity(blit::Point cell) const {
    const auto found=asset_->solid_overrides.find({cell.x,cell.y});
    return found==asset_->solid_overrides.end()?sdk::SolidOverride::Inherit:found->second?sdk::SolidOverride::Solid:sdk::SolidOverride::Walkable;
  }
  void TilePreview::set_solidity(blit::Point cell,sdk::SolidOverride value) {
    if(value==sdk::SolidOverride::Inherit) asset_->solid_overrides.erase({cell.x,cell.y});
    else asset_->solid_overrides[{cell.x,cell.y}]=value==sdk::SolidOverride::Solid;
  }
  void TilePreview::write_solidity(nlohmann::json &sidecar,const SolidOverrides &overrides) {
    auto values=nlohmann::json::array();
    for(const auto &[point,solid]:overrides) values.push_back({{"x",point.first},{"y",point.second},{"solid",solid}});
    if(values.empty()) sidecar.erase("solid_overrides");else sidecar["solid_overrides"]=std::move(values);
  }
  void TilePreview::exchange_map(std::unique_ptr<blit::Map> &map,SolidOverrides &overrides) {
    asset_->solid_overrides.swap(overrides);
    if(map) {
      asset_->map.swap(map);
      const auto layers=asset_->map->layer_order.size();
      visible_.resize(layers,1);asset_->image_layers.resize(layers);asset_->object_layers.resize(layers);
    }
    invalidate();
  }
  void TilePreview::append_layer(const std::string &name) {
    if(name.empty() || name.size()>255 || name.find_first_not_of(" \t")==name.npos || name.find("##")!=name.npos || map()->layers.count(name)) throw std::runtime_error("Choose a unique layer name (1-255 bytes, without ##).");
    if(map()->layers.size()>=blit::MapCodecLimits::max_layers) throw std::runtime_error("Native layer limit reached.");
    const uint64_t area=uint64_t(map()->bounds.w)*map()->bounds.h;
    uint64_t stored=0;for(const auto &[key,layer]:map()->layers) {stored+=layer.tiles.size();for(const auto &chunk:layer.chunks) stored+=chunk.tiles.size();}
    if(!map()->infinite && area>blit::MapCodecLimits::max_cells-stored) throw std::runtime_error("Another dense layer exceeds the native stored-cell limit.");
    map()->add_layer(name,map()->infinite?std::vector<blit::TileRef>{}:std::vector<blit::TileRef>(size_t(area)));
    visible_.push_back(1);asset_->image_layers.resize(map()->layer_order.size());asset_->object_layers.resize(map()->layer_order.size());invalidate();
  }
  void TilePreview::pop_layer() {map()->layers.erase(map()->layer_order.back());map()->layer_order.pop_back();visible_.pop_back();invalidate();}
  void TilePreview::draw_layers(size_t &selected) {
    if(!error_.empty()) ImGui::TextWrapped("%s",error_.c_str());
    if(!map()) return;
    for(size_t i=0;i<visible_.size();++i) {
      const auto &layer=map()->layers.at(map()->layer_order[i]);ImGui::PushID(int(i));
      int depth=0;for(int parent=layer.parent;parent>=0;parent=map()->layers.at(map()->layer_order[size_t(parent)]).parent) ++depth;
      const float indent=depth*ImGui::GetFontSize()*.7f;
      if(indent>0.0f) ImGui::Indent(indent);
      const float row_height=ImGui::GetFrameHeight();
      const bool authored_visible=i<layers_.size() && layers_[i].visible;
      ImGui::BeginDisabled(!authored_visible);bool shown=visible_[i]!=0;
      if(ImGui::Checkbox("##visible in editor",&shown)) {visible_[i]=shown;++generation_;}ImGui::EndDisabled();
      if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) ImGui::SetTooltip("%s",authored_visible?"Visible in editor (view only). Select the name separately to choose a paint target.":"Hidden by authored layer/group visibility. Enable Authored visible on that layer/group before showing or painting it.");
      ImGui::SameLine(0,ImGui::GetStyle().ItemInnerSpacing.x);
      selectable_row_background(selected==i,row_height);
      const auto &label=layer.name.empty()?map()->layer_order[i]:layer.name;
      if(literal_selectable("##layer",label.c_str(),selected==i,ImGui::GetStyle().FramePadding.x*2.0f,row_height,false)) selected=i;
      item_tooltip("%s%s · %s",map()->layer_order[i].c_str(),layer.locked?" · Locked":"",layer.kind==blit::MapLayerKind::Tile?"Tile layer":layer.kind==blit::MapLayerKind::Image?"Image layer":layer.kind==blit::MapLayerKind::Object?"Object layer":"Group");
      if(indent>0.0f) ImGui::Unindent(indent);ImGui::PopID();
    }
  }

  bool TilePreview::unchanged(const std::filesystem::path &path) const {
    return map() && read_asset(path) == *original_;
  }

  bool TilePreview::save(const std::filesystem::path &path, std::string &error) {
    try {
      const std::string changed = "Map changed on disk; reload before saving.";
      if(!unchanged(path)) throw std::runtime_error(changed);
      auto output = blit::write_map(*map());
      if(output.empty() || output.size()>blit::MapCodecLimits::max_bytes) throw std::runtime_error("Cannot serialize native map within its resource limits.");
      publish_file(path, {reinterpret_cast<const char *>(output.data()), output.size()}, [&] { return unchanged(path); }, changed);
      original_ = std::make_shared<const std::vector<uint8_t>>(std::move(output));
      error.clear();
      return true;
    } catch(const std::exception &failure) { error = failure.what(); return false; }
  }

  void TilePreview::finish_frame() {
    retired_.clear();
    // A map tab that was not drawn last frame gives its viewport-sized composite back; showing it again recomposites once.
    if(composite_image_.texture && composite_frame_ < ImGui::GetFrameCount() - 1) release_composite();
  }

  void TilePreview::release_composite() {
    if(composite_locked_) {SDL_UnlockTexture(composite_image_.texture.get());composite_locked_=false;}
    if(composite_image_.texture) retired_.push_back(std::move(composite_image_));
    composite_image_={};
    composite_surface_.reset();
    composite_signature_=UINT64_MAX;
  }

  bool TilePreview::begin_composite(SDL_Renderer *renderer,ImVec2 size,blit::MapProjectionRect view,float zoom,uint64_t revision,ImU32 background,uint32_t time) {
    if(composite_locked_) {SDL_UnlockTexture(composite_image_.texture.get());composite_locked_=false;}
    // The composite is re-rendered only when something it shows changed. The signature hashes the document revision,
    // the load generation, the background, the exact view rectangle bits and each animation's current frame. Zoom is
    // kept beside the hash and compared exactly, so a zoom change is never lost to a hash collision.
    uint64_t signature=revision^(generation_*0x9e3779b97f4a7c15ull)^background;
    const auto hash=[&](uint64_t value) {signature^=value+0x9e3779b97f4a7c15ull+(signature<<6)+(signature>>2);};
    for(const double value:{view.x,view.y,view.w,view.h}) {uint64_t bits;std::memcpy(&bits,&value,sizeof(bits));hash(bits);}
    for(const auto &animation:asset_->animations) {hash(animation.cell);hash(sdk::tile_animation_cell(animation,time));}
    const int width=std::max(1,int(std::ceil(size.x))),height=std::max(1,int(std::ceil(size.y)));
    const bool resized=!composite_image_.texture || composite_image_.width!=width || composite_image_.height!=height;
    recomposite_=resized || composite_signature_!=signature || cached_zoom_!=zoom;
    view_=view;
    if(!recomposite_) return false;
    if(resized) {
      if(width>8192 || height>8192 || uint64_t(width)*height>16777216) throw std::runtime_error("Viewport exceeds the 16-million-pixel authoring buffer limit. Reduce the editor window size.");
      composite_surface_.reset();
      if(composite_image_.texture) retired_.push_back(std::move(composite_image_));
      composite_image_={};
      composite_image_.texture.reset(SDL_CreateTexture(renderer,SDL_PIXELFORMAT_RGBA32,SDL_TEXTUREACCESS_STREAMING,width,height));
      if(!composite_image_.texture || SDL_SetTextureBlendMode(composite_image_.texture.get(),SDL_BLENDMODE_BLEND)!=0 || SDL_SetTextureScaleMode(composite_image_.texture.get(),SDL_ScaleModeNearest)!=0) throw std::runtime_error(SDL_GetError());
      composite_image_.width=width;composite_image_.height=height;
    }
    void *pixels=nullptr;int pitch=0;
    if(SDL_LockTexture(composite_image_.texture.get(),nullptr,&pixels,&pitch)!=0) throw std::runtime_error(SDL_GetError());
    composite_locked_=true;
    auto *bytes=static_cast<uint8_t *>(pixels);
    if(!composite_surface_) composite_surface_=std::make_unique<blit::Surface>(bytes,blit::PixelFormat::RGBA,blit::Size(width,height));
    // The renderer may hand back a different buffer, with padded rows, on every lock.
    composite_surface_->data=bytes;composite_surface_->row_stride=uint16_t(pitch);
    // Locked memory does not keep the last frame, so every pixel is repainted.
    for(int y=0;y<height;++y) {auto *row=reinterpret_cast<uint32_t *>(bytes+size_t(y)*size_t(pitch));std::fill(row,row+width,uint32_t(background));}
    pending_signature_=signature;composite_zoom_=zoom;return true;
  }
  void TilePreview::composite_layer(size_t index,uint32_t time) {
    if(recomposite_ && visible(index)) compositor_.draw_layer(index,*composite_surface_,view_,{},time,composite_zoom_);
  }
  void TilePreview::composite_sprite(blit::Surface &image,blit::Rect source,ImVec2 position,float zoom,bool flip) {
    if(!recomposite_) return;
    const blit::MapTileArt art{&image,source,{},source.size()};
    blit::draw_map_art(*composite_surface_,art,{position.x,position.y},{},source.size(),flip?4:0,false,0,zoom);
  }
  void TilePreview::finish_composite(ImDrawList &draw,ImVec2 top,ImVec2 bottom) {
    if(composite_locked_) {SDL_UnlockTexture(composite_image_.texture.get());composite_locked_=false;}
    if(composite_image_.texture) {draw.AddImage(reinterpret_cast<ImTextureID>(composite_image_.texture.get()),top,bottom);composite_frame_=ImGui::GetFrameCount();}
    if(recomposite_) {composite_signature_=pending_signature_;cached_zoom_=composite_zoom_;}
    recomposite_=false;
  }
  void TilePreview::draw_art(ImDrawList &draw,const sdk::NativeMapData::TileArt &art,blit::MapProjectionPoint anchor,blit::MapProjectionPoint pivot,blit::MapProjectionPoint size,uint8_t transform,float rotation,ImVec2 top,ImVec2 bottom,double x,double y,double zoom,ImU32 tint) const {
    if(art.page>=pages_.size()) return;const auto &image=pages_[art.page].image;
    const blit::MapProjectionPoint local{(top.x+bottom.x)*.5+(anchor.x-x)*zoom,(top.y+bottom.y)*.5+(anchor.y-y)*zoom};
    const auto quad=blit::map_art_quad(local,pivot,size,transform,map()->projection.kind==blit::MapProjectionKind::Hexagonal,rotation,zoom);
    ImVec2 points[4];for(unsigned i=0;i<4;++i) points[i]={quad[i].x,quad[i].y};
    const auto &s=art.source;const float u=float(s.x)/image.width,v=float(s.y)/image.height,du=float(s.w)/image.width,dv=float(s.h)/image.height;
    draw.AddImageQuad(reinterpret_cast<ImTextureID>(image.texture.get()),points[0],points[1],points[2],points[3],{u,v},{u+du,v},{u+du,v+dv},{u,v+dv},tint);
  }
  std::optional<blit::TileRef> TilePreview::draw_palette(blit::TileRef first,uint64_t count) {
    const auto begin=std::lower_bound(known_refs_.begin(),known_refs_.end(),first);
    const uint64_t end_ref=uint64_t(first)+count;
    const auto end=std::lower_bound(begin,known_refs_.end(),end_ref,[](blit::TileRef ref,uint64_t limit) {return uint64_t(ref)<limit;});
    const int entries=int(end-begin);const float cell=ImGui::GetFontSize()*3,padding=ImGui::GetStyle().ItemSpacing.x;
    const int columns=std::max(1,int((ImGui::GetContentRegionAvail().x+padding)/(cell+padding)));
    std::optional<blit::TileRef> picked;
    ImGui::BeginChild("Native tile palette",ImVec2(0,ImGui::GetFontSize()*15));
    ImGuiListClipper clipper;clipper.Begin((entries+columns-1)/columns,cell+ImGui::GetStyle().ItemSpacing.y);
    while(clipper.Step()) for(int row=clipper.DisplayStart;row<clipper.DisplayEnd;++row) for(int col=0;col<columns;++col) {
      const int index=row*columns+col;if(index>=entries) break;if(col) ImGui::SameLine();
      const auto ref=begin[index];const auto position=ImGui::GetCursorScreenPos();ImGui::PushID(index);
      if(ImGui::InvisibleButton("Tile",{cell,cell})) picked=ref;
      const auto art=asset_->tiles.find(ref);
      if(art!=asset_->tiles.end()) {
        const auto size=art->second.source.size();const float scale=std::min(cell/size.w,cell/size.h);
        const ImVec2 min{position.x+(cell-size.w*scale)*.5f,position.y+(cell-size.h*scale)*.5f};
        draw_tile(*ImGui::GetWindowDrawList(),ref,min,{min.x+size.w*scale,min.y+size.h*scale});
        item_tooltip("Native tile %u · %d × %d\n%s",ref,size.w,size.h,asset_->pages[art->second.page].image.c_str());
      } else {
        char label[48];std::snprintf(label,sizeof(label),"%u\nNo pixels",ref);ImGui::GetWindowDrawList()->AddText(position,ImGui::GetColorU32(ImGuiCol_TextDisabled),label);
        item_tooltip("Native tile %u · metadata only · no pixels. This is a legitimate nonvisual cell, not a missing-image placeholder.",ref);
      }
      ImGui::PopID();
    }
    ImGui::EndChild();if(!entries) ImGui::TextDisabled("No prepared art in this tileset range.");return picked;
  }
  void TilePreview::draw_tile(ImDrawList &draw,blit::TileRef tile,ImVec2 min,ImVec2 max,ImU32 tint) const {
    const auto found=asset_->tiles.find(tile);if(found==asset_->tiles.end()) return;
    const auto &art=found->second;const auto &image=pages_[art.page].image;const auto &s=art.source;
    draw.AddImage(reinterpret_cast<ImTextureID>(image.texture.get()),min,max,{float(s.x)/image.width,float(s.y)/image.height},{float(s.x+s.w)/image.width,float(s.y+s.h)/image.height},tint);
  }
  void TilePreview::draw_tile_at(ImDrawList &draw,blit::TileRef tile,blit::Point cell,ImVec2 top,ImVec2 bottom,double x,double y,double zoom,ImU32 tint) const {
    const auto found=asset_->tiles.find(tile);if(found==asset_->tiles.end() || !map()) return;
    const auto &art=found->second;const auto position=blit::map_tile_position(map()->projection,cell,art.draw_size,art.offset,art.box_size);
    draw_art(draw,art,position,{},art.draw_size,0,0,top,bottom,x,y,zoom,tint);
  }
  void TilePreview::draw_property(ImDrawList &draw,const sdk::TilesetDescriptor::Assignments *property,bool solid,ImVec2 top,ImVec2 bottom,double x,double y,double zoom) const {
    if(!map() || (!solid && (!property || !property->any()))) return;
    const auto candidates=map()->visible_cells(view_);
    // The overlay is viewport-bounded, including sparse negative coordinates.
    if(!candidates.fits_cell_budget(262144)) {draw.AddText({top.x+ImGui::GetFontSize(),top.y+ImGui::GetFontSize()},ImGui::GetColorU32(ImGuiCol_TextDisabled),"Tile property overlay hidden at this zoom");return;}
    for(int64_t cy=candidates.y;cy<int64_t(candidates.y)+candidates.h;++cy) for(int64_t cx=candidates.x;cx<int64_t(candidates.x)+candidates.w;++cx) {
      const blit::Point cell{int32_t(cx),int32_t(cy)};bool hit=false;
      const auto override=solid?solidity(cell):sdk::SolidOverride::Inherit;
      if(override!=sdk::SolidOverride::Inherit) hit=override==sdk::SolidOverride::Solid;
      else if(property) for(const auto &[key,layer]:map()->layers) if(property->test(layer.tile_at(cell))) {hit=true;break;}
      if(!hit) continue;
      std::array<blit::MapProjectionPoint,6> vertices;const auto count=map()->projection.cell_polygon(cell,vertices);ImVec2 points[6];
      for(unsigned i=0;i<count;++i) points[i]={float((top.x+bottom.x)*.5+(vertices[i].x-x)*zoom),float((top.y+bottom.y)*.5+(vertices[i].y-y)*zoom)};
      draw.AddConvexPolyFilled(points,int(count),IM_COL32(255,164,57,120));
    }
  }
}
