#pragma once

#include "../libs/game_scene/map_compositor.hpp"
#include "../libs/world/map_layer_state.hpp"
#include "map_solidity.hpp"
#include "preview_image.hpp"
#include <filesystem>
#include <map>
#include <memory>
#include <utility>
#include <vector>
#include <imgui.h>
#include <SDL.h>

namespace editor {
  /// @brief A native .map loaded for the viewport: its tile art, layers, solidity overrides and a cached composite.
  ///
  /// Drawing a frame is begin_composite(), then composite_layer() and composite_sprite() in paint order, then
  /// finish_composite(). The composite is only re-rendered when something it shows changed.
  class TilePreview {
  public:
    /// @brief Loads a map and its tilesets. On failure error() is set and the previous map stays loaded.
    /// @param renderer Renderer for tile art textures.
    /// @param root Project root.
    /// @param map Project-relative .map path.
    void load(SDL_Renderer *renderer,const std::filesystem::path &root,const std::string &map);
    /// @brief Frees textures retired last frame, and the composite of a map whose view was not drawn last frame.
    void finish_frame();
    /// @brief Gives back the viewport composite texture; the next composite recreates it.
    void release_composite();
    /// @brief Moves every texture into `retired`, so the caller frees them after the frame that may still draw them.
    /// @param retired Receives the textures.
    void retire_images(std::vector<PreviewImage> &retired);
    /// @brief Sets the visible map rectangle used by layer_local() outside a composite.
    /// @param view Visible map area, in map projection units.
    void set_view(blit::MapProjectionRect view) {view_=view;}
    /// @brief Converts a world point into a layer's own coordinates, applying its offset and parallax.
    /// @param layer Layer index in paint order.
    /// @param world Point in map projection units.
    /// @return The point in the layer; `world` unchanged for an unknown layer.
    blit::MapProjectionPoint layer_local(size_t layer,blit::MapProjectionPoint world) const;
    /// @brief Starts a frame's composite.
    /// @param renderer Renderer owning the composite texture.
    /// @param size Viewport size in pixels.
    /// @param view Visible map area.
    /// @param zoom Screen pixels per map pixel.
    /// @param revision Document revision; any change re-renders.
    /// @param background Clear colour.
    /// @param time Animation time in milliseconds.
    /// @return True when the composite must be re-rendered this frame; the composite calls are no-ops otherwise.
    bool begin_composite(SDL_Renderer *renderer,ImVec2 size,blit::MapProjectionRect view,float zoom,uint64_t revision,ImU32 background,uint32_t time);
    /// @brief Draws one visible layer into the composite.
    /// @param index Layer index in paint order.
    /// @param time Animation time in milliseconds.
    void composite_layer(size_t index,uint32_t time);
    /// @brief Draws a sprite into the composite between layers.
    /// @param image Sprite atlas.
    /// @param source Atlas rectangle.
    /// @param position Top-left in composite pixels.
    /// @param zoom Scale.
    /// @param flip Mirror horizontally.
    void composite_sprite(blit::Surface &image,blit::Rect source,ImVec2 position,float zoom,bool flip);
    /// @brief The composite being re-rendered, for drawing other 2D content between layers and sprites.
    /// @return The surface in viewport pixels, or null when this frame reuses the last composite.
    blit::Surface *composite_target() {return recomposite_?composite_surface_.get():nullptr;}
    /// @brief Draws the composite into the viewport and remembers what it shows.
    /// @param draw Target draw list.
    /// @param top Top-left screen corner.
    /// @param bottom Bottom-right screen corner.
    void finish_composite(ImDrawList &draw,ImVec2 top,ImVec2 bottom);
    /// @brief Rebuilds layer state after the map's layers changed; newly visible layers are shown again.
    void invalidate();
    /// @brief Draws the property overlay for one cell.
    /// @param draw Target draw list.
    /// @param property Properties assigned to the cell's tile, or null.
    /// @param solid Whether the cell is solid.
    /// @param top Viewport top-left corner.
    /// @param bottom Viewport bottom-right corner.
    /// @param x Map x of the viewport's left edge.
    /// @param y Map y of the viewport's top edge.
    /// @param zoom Screen pixels per map pixel.
    void draw_property(ImDrawList &draw,const sdk::TilesetDescriptor::Assignments *property,bool solid,ImVec2 top,ImVec2 bottom,double x,double y,double zoom) const;
    /// @brief Draws one tile's art into a screen rectangle, for palettes and brush previews.
    /// @param draw Target draw list.
    /// @param tile Map tile reference.
    /// @param min Top-left screen corner.
    /// @param max Bottom-right screen corner.
    /// @param tint Colour multiplier.
    void draw_tile(ImDrawList &draw,blit::TileRef tile,ImVec2 min,ImVec2 max,ImU32 tint=IM_COL32_WHITE) const;
    /// @brief Draws one tile's art at a map cell, for the brush preview.
    /// @param draw Target draw list.
    /// @param tile Map tile reference.
    /// @param cell Map cell.
    /// @param top Viewport top-left corner.
    /// @param bottom Viewport bottom-right corner.
    /// @param x Map x of the viewport's left edge.
    /// @param y Map y of the viewport's top edge.
    /// @param zoom Screen pixels per map pixel.
    /// @param tint Colour multiplier.
    void draw_tile_at(ImDrawList &draw,blit::TileRef tile,blit::Point cell,ImVec2 top,ImVec2 bottom,double x,double y,double zoom,ImU32 tint) const;
    /// @brief Draws a grid of the map's known tiles in a range.
    /// @param first First tile reference shown.
    /// @param count Number of references in the range.
    /// @return The clicked tile, if any.
    std::optional<blit::TileRef> draw_palette(blit::TileRef first=1,uint64_t count=UINT32_MAX);
    /// @brief Reports whether a reference has art in the loaded tilesets.
    /// @param tile Map tile reference; 0 (empty) always counts.
    /// @return True when the tile can be drawn.
    bool has_tile(blit::TileRef tile) const {return !tile || asset_->has_tile(tile);}
    /// @brief The map's tile animations.
    /// @return Animations from every tileset.
    const auto &animations() const {return asset_->animations;}
    /// @brief The map's tile property assignments.
    /// @return Properties from every tileset.
    const auto &properties() const {return asset_->properties;}
    /// @brief The cell's solidity override from the map sidecar.
    /// @param cell Map cell.
    /// @return Inherit when the tile's own solidity applies.
    sdk::SolidOverride solidity(blit::Point cell) const;
    /// @brief Sets or clears a cell's solidity override.
    /// @param cell Map cell.
    /// @param value Inherit removes the override.
    void set_solidity(blit::Point cell,sdk::SolidOverride value);
    /// @brief Writes the solidity overrides into a sidecar JSON object, removing the key when there are none.
    /// @param sidecar Map sidecar object, edited in place.
    void write_solidity(nlohmann::json &sidecar) const {write_solidity(sidecar,asset_->solid_overrides);}
    /// @brief Solidity by cell x and y; true is solid.
    using SolidOverrides=std::map<std::pair<int,int>,bool>;
    /// @brief write_solidity() for overrides that are not in a loaded map.
    /// @param sidecar Map sidecar object, edited in place.
    /// @param overrides Overrides to write.
    static void write_solidity(nlohmann::json &sidecar,const SolidOverrides &overrides);
    /// @brief Swaps the loaded map's content, for restoring a safety copy and its Undo.
    /// @param map Map with the same tilesets, replaced by the current one; null keeps the current map.
    /// @param overrides Solidity overrides, replaced by the current ones.
    void exchange_map(std::unique_ptr<blit::Map> &map,SolidOverrides &overrides);
    /// @brief The map file's bytes as loaded or last saved.
    /// @return Bytes of the .map file, which never change, so another thread can read them.
    const std::shared_ptr<const std::vector<uint8_t>> &original() const {return original_;}
    /// @brief Draws the layer list with visibility toggles and nesting.
    /// @param selected Selected layer index, updated on click.
    void draw_layers(size_t &selected);
    /// @brief Adds an empty tile layer at the top.
    /// @param name Unique name, 1-255 bytes, without "##".
    /// @throws std::runtime_error For a bad name or when the map's native limits are reached.
    void append_layer(const std::string &name);
    /// @brief Removes the top layer; the Undo of append_layer().
    void pop_layer();
    /// @brief The last load error.
    /// @return A message, or an empty string.
    const std::string &error() const {return error_;}
    /// @brief The loaded map, edited in place by the paint tools.
    /// @return The map, or null before a successful load.
    blit::Map *map() const {return asset_->map.get();}
    /// @brief Reports whether a layer and every parent are shown.
    /// @param layer Layer index in paint order.
    /// @return True when the layer is drawn.
    bool visible(size_t layer) const;
    /// @brief The loaded map with its tilesets.
    /// @return The native map data.
    const sdk::NativeMapData &data() const {return *asset_;}
    /// @brief Number of tile references with art.
    /// @return Count of known references.
    size_t tile_count() const {return known_refs_.size();}
    /// @brief Reports whether the file on disk still holds the bytes that were loaded or last saved.
    /// @param path Absolute .map path.
    /// @return False when another program changed the file.
    bool unchanged(const std::filesystem::path &path) const;
    /// @brief Saves the map through a staged file, refusing when it changed on disk.
    /// @param path Absolute .map path.
    /// @param error Receives the failure message.
    /// @return True on success.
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
    std::vector<uint8_t> visible_;
    std::shared_ptr<const std::vector<uint8_t>> original_=std::make_shared<const std::vector<uint8_t>>();
    std::vector<blit::TileRef> known_refs_;
    std::string error_;
    blit::MapProjectionRect view_{};
  };
}
