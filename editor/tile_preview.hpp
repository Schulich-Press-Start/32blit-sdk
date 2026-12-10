#pragma once

#include "../libs/game_scene/map_compositor.hpp"
#include "../libs/world/map_layer_state.hpp"
#include "map_solidity.hpp"
#include "preview_image.hpp"
#include <filesystem>
#include <imgui.h>
#include <SDL.h>

namespace editor {
  class TilePreview {
  public:
    void load(SDL_Renderer *renderer,const std::filesystem::path &root,const std::string &map);
    /// @brief Frees textures retired last frame, and the composite of a map whose view was not drawn last frame.
    void finish_frame();
    /// @brief Gives back the viewport composite texture; the next composite recreates it.
    void release_composite();
    void retire_images(std::vector<PreviewImage> &retired);
    void set_view(blit::MapProjectionRect view) {view_=view;}
    blit::MapProjectionPoint layer_local(size_t layer,blit::MapProjectionPoint world) const;
    bool begin_composite(SDL_Renderer *renderer,ImVec2 size,blit::MapProjectionRect view,float zoom,uint64_t revision,ImU32 background,uint32_t time);
    void composite_layer(size_t index,uint32_t time);
    void composite_sprite(blit::Surface &image,blit::Rect source,ImVec2 position,float zoom,bool flip);
    void finish_composite(ImDrawList &draw,ImVec2 top,ImVec2 bottom);
    void invalidate();
    void draw_property(ImDrawList &draw,const sdk::TilesetDescriptor::Assignments *property,bool solid,ImVec2 top,ImVec2 bottom,double x,double y,double zoom) const;
    void draw_tile(ImDrawList &draw,blit::TileRef tile,ImVec2 min,ImVec2 max,ImU32 tint=IM_COL32_WHITE) const;
    void draw_tile_at(ImDrawList &draw,blit::TileRef tile,blit::Point cell,ImVec2 top,ImVec2 bottom,double x,double y,double zoom,ImU32 tint) const;
    std::optional<blit::TileRef> draw_palette(blit::TileRef first=1,uint64_t count=UINT32_MAX);
    bool has_tile(blit::TileRef tile) const {return !tile || asset_->has_tile(tile);}
    const auto &animations() const {return asset_->animations;}
    const auto &properties() const {return asset_->properties;}
    sdk::SolidOverride solidity(blit::Point cell) const;
    void set_solidity(blit::Point cell,sdk::SolidOverride value);
    void write_solidity(nlohmann::json &sidecar) const;
    void draw_layers(size_t &selected);
    void append_layer(const std::string &name);
    void pop_layer();
    const std::string &error() const {return error_;}
    blit::Map *map() const {return asset_->map.get();}
    bool visible(size_t layer) const;
    const sdk::NativeMapData &data() const {return *asset_;}
    size_t tile_count() const {return known_refs_.size();}
    bool unchanged(const std::filesystem::path &path) const;
    bool save(const std::filesystem::path &path,std::string &error);
  private:
    void draw_art(ImDrawList &draw,const sdk::NativeMapData::TileArt &art,blit::MapProjectionPoint anchor,blit::MapProjectionPoint pivot,blit::MapProjectionPoint size,uint8_t transform,float rotation,ImVec2 top,ImVec2 bottom,double x,double y,double zoom,ImU32 tint) const;
    struct Page {PngPixels pixels;std::unique_ptr<blit::Surface> surface;PreviewImage image;};
    std::shared_ptr<sdk::NativeMapAsset> asset_=std::make_shared<sdk::NativeMapAsset>();
    sdk::MapCompositor compositor_;
    std::vector<sdk::MapLayerState> layers_;
    std::vector<Page> pages_;
    std::vector<PreviewImage> retired_;
    PreviewImage composite_image_;
    std::unique_ptr<blit::Surface> composite_surface_;
    uint64_t generation_=0,composite_signature_=UINT64_MAX,pending_signature_=0;
    float composite_zoom_=0,cached_zoom_=0;
    bool recomposite_=false,composite_locked_=false;
    int composite_frame_=-1;
    std::vector<uint8_t> visible_,original_;
    std::vector<blit::TileRef> known_refs_;
    std::string error_;
    blit::MapProjectionRect view_{};
  };
}
