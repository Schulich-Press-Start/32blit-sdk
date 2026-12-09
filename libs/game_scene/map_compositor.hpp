#pragma once

#include "native_map_data.hpp"
#include <memory>
#include <vector>

namespace sdk {
  struct ImageAsset;
  // Immutable prepared native map, shared by scene playback and authoring views.
  // All paths, descriptors, pages and layer metadata are resolved at preparation.
  struct NativeMapAsset : NativeMapData {
    std::vector<std::shared_ptr<ImageAsset>> images; // Same order as pages.
    std::vector<blit::Surface *> prepared_pages; // Borrowed pages; images or the host pin storage.
    std::vector<blit::MapTileArt> prepared_tiles; // Sparse, sorted native refs.
  };

  /// Project the original frame's feet, then apply sprite art offsets afterward.
  inline blit::MapProjectionPoint map_sprite_origin(const blit::Map &map, blit::MapProjectionPoint logical_position, blit::Size frame) {
    const auto feet = map.logical_to_world_precise({logical_position.x + frame.w * .5, logical_position.y + frame.h});
    return {feet.x - frame.w * .5, feet.y - frame.h};
  }

  // Smaller layer numbers paint in front, with document order breaking ties.
  // A compositor owns only reusable drawing workspace; its asset stays immutable.
  class MapCompositor {
  public:
    MapCompositor();
    ~MapCompositor();
    MapCompositor(MapCompositor &&) noexcept;
    MapCompositor &operator=(MapCompositor &&) noexcept;
    MapCompositor(const MapCompositor &) = delete;
    MapCompositor &operator=(const MapCompositor &) = delete;

    void prepare(std::shared_ptr<const NativeMapAsset> asset);
    const std::shared_ptr<const NativeMapAsset> &asset() const { return asset_; }
    size_t layer_count() const;
    const blit::MapLayer &layer(size_t index) const;
    void draw_layer(size_t index, blit::Surface &target, blit::MapProjectionRect viewport,
                    blit::Point destination = {}, uint32_t time = 0, float scale = 1) const;
    void draw(blit::Surface &target, blit::MapProjectionRect viewport,
              blit::Point destination = {}, uint32_t time = 0, float scale = 1) const;
    size_t memory_size() const;

  private:
    struct State;
    std::shared_ptr<const NativeMapAsset> asset_;
    std::unique_ptr<State> state_;
  };
}
