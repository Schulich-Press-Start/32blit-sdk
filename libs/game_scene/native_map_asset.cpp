#include "project_assets.hpp"
#include "map_compositor.hpp"


namespace sdk {
  std::shared_ptr<const NativeMapAsset> ProjectAssets::tilemap(std::string_view name) {
    prune();
    const auto resolved = resource_path(name);
    if(const auto found = tilemaps_.find(resolved); found != tilemaps_.end())
      if(auto value = found->second.lock()) return value;
    auto asset = std::make_shared<NativeMapAsset>();
    try {
      static_cast<NativeMapData &>(*asset) = prepare_native_map(name, {
        [this](std::string_view path, size_t limit) { return *text(path, limit); },
        [this](std::string_view name) { return std::filesystem::exists(path(name)); },
        [this, &asset](std::string_view path, int key) {
          auto page = image(path, key);
          const auto size = page->surface.bounds;
          asset->images.push_back(std::move(page));
          asset->prepared_pages.push_back(&asset->images.back()->surface);
          return size;
        }
      });
    } catch(const NativeMapError &error) { throw ProjectAssetError(error.path, error.what()); }
    asset->prepared_tiles.reserve(asset->tiles.size());
    for(const auto &[ref, tile] : asset->tiles) {
      blit::MapTileArt art;
      art.ref = ref;
      art.surface = &asset->images.at(tile.page)->surface;
      art.source = tile.source;
      art.offset = tile.offset;
      art.draw_size = tile.draw_size;
      art.box_size = tile.box_size;
      asset->prepared_tiles.push_back(art);
    }
    asset->byte_cost += sizeof(NativeMapAsset) - sizeof(NativeMapData) + asset->images.capacity() * sizeof(asset->images.front()) +
      asset->prepared_tiles.capacity() * sizeof(blit::MapTileArt) + asset->prepared_pages.capacity() * sizeof(blit::Surface *);
    tilemaps_.emplace(resolved, asset);
    return asset;
  }
}
