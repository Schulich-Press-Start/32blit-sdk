#pragma once

#include "native_map_data.hpp"
#include <memory>
#include <vector>

namespace sdk {
  struct ImageAsset;
  /// @brief Immutable prepared native map, shared by scene playback and authoring views.
  /// All paths, descriptors, pages and layer metadata are resolved at preparation.
  struct NativeMapAsset : NativeMapData {
    /// @brief Decoded images, in the same order as pages.
    std::vector<std::shared_ptr<ImageAsset>> images;
    /// @brief Borrowed page surfaces, same order as pages; images or the host pin storage.
    std::vector<blit::Surface *> prepared_pages;
    /// @brief Drawable art for each tile with an image, sorted by global reference.
    std::vector<blit::MapTileArt> prepared_tiles;
  };

  /// Project the original frame's feet, then apply sprite art offsets afterward.
  inline blit::MapProjectionPoint map_sprite_origin(const blit::Map &map, blit::MapProjectionPoint logical_position, blit::Size frame) {
    const auto feet = map.logical_to_world_precise({logical_position.x + frame.w * .5, logical_position.y + frame.h});
    return {feet.x - frame.w * .5, feet.y - frame.h};
  }

  /// @brief Draws a NativeMapAsset's tile, image and object layers.
  /// Smaller layer numbers paint in front, with document order breaking ties.
  /// A compositor owns only reusable drawing workspace; its asset stays immutable.
  class MapCompositor {
  public:
    /// @brief Create an empty compositor; it draws nothing until prepare().
    MapCompositor();
    /// @brief Release the workspace and this compositor's share of the asset.
    ~MapCompositor();
    /// @brief Take over another compositor's asset and workspace.
    MapCompositor(MapCompositor &&) noexcept;
    /// @brief Take over another compositor's asset and workspace, releasing this one's.
    MapCompositor &operator=(MapCompositor &&) noexcept;
    MapCompositor(const MapCompositor &) = delete;
    MapCompositor &operator=(const MapCompositor &) = delete;

    /// @brief Share @p asset and build per-layer drawing state and paint order.
    /// @param asset Map to draw; null leaves the compositor empty.
    void prepare(std::shared_ptr<const NativeMapAsset> asset);
    /// @brief The prepared asset.
    /// @return The shared asset, or null before prepare().
    const std::shared_ptr<const NativeMapAsset> &asset() const { return asset_; }
    /// @brief Number of map layers, including groups.
    /// @return Layers in document order; 0 before prepare().
    size_t layer_count() const;
    /// @brief A map layer in document order.
    /// @param index Below layer_count().
    /// @return The layer.
    /// @throws std::out_of_range when @p index is out of range.
    const blit::MapLayer &layer(size_t index) const;
    /// @brief Draw one layer with its parallax, opacity, tint and blend mode, clipped to the
    /// destination rectangle and the target's clip. Groups, hidden or fully transparent layers,
    /// empty viewports and nonpositive or non-finite scales draw nothing.
    /// @param index Layer in document order, below layer_count().
    /// @param target Surface to draw on; its clip and pen are restored afterward.
    /// @param viewport Visible map area in map pixels.
    /// @param destination Top-left of the drawn area on @p target.
    /// @param time Milliseconds used to pick tile animation frames.
    /// @param scale Screen pixels per map pixel.
    /// @throws std::out_of_range when @p index is out of range.
    void draw_layer(size_t index, blit::Surface &target, blit::MapProjectionRect viewport,
                    blit::Point destination = {}, uint32_t time = 0, float scale = 1) const;
    /// @brief Draw every layer back to front with draw_layer(); same parameters.
    void draw(blit::Surface &target, blit::MapProjectionRect viewport,
              blit::Point destination = {}, uint32_t time = 0, float scale = 1) const;
    /// @brief Estimated bytes of drawing workspace, excluding the shared asset.
    /// @return Approximate bytes.
    size_t memory_size() const;

  private:
    struct State;
    std::shared_ptr<const NativeMapAsset> asset_;
    std::unique_ptr<State> state_;
  };
}
