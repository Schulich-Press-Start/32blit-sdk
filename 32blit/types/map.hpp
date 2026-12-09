#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <string>
#include <map>
#include <vector>
#include <functional>

#include "../graphics/surface.hpp"
#include "map_projection.hpp"

namespace blit {
  struct Map;
  enum class MapLayerKind : uint8_t { Tile, Image, Object, Group };
  enum class MapRenderOrder : uint8_t { RightDown, RightUp, LeftDown, LeftUp };

  struct MapChunk {
    Rect bounds;
    std::vector<TileRef> tiles;
    std::vector<uint8_t> transforms;
    /// Derived gameplay flags, not serialized cell data.
    std::vector<uint8_t> flags;
  };

  struct MapTileset {
    TileRef first_ref = 1;
    uint32_t tile_count = 0;
    std::string source, metadata;
  };

  struct MapTileArt {
    Surface *surface = nullptr;
    Rect source;
    MapProjectionPoint offset{}, draw_size{};
    TileRef ref = 0;
    MapProjectionPoint box_size{};
  };

  struct MapDrawCell {
    Point cell;
    uint32_t chunk, index;
    double depth;
  };

  struct MapLayer {
    Map *map = nullptr;
    std::string name;
    std::vector<TileRef> tiles;
    std::vector<uint8_t> transforms;
    std::vector<MapChunk> chunks;
    /// Prepared only for nonorthogonal or sparse maps, independent of mutable tile refs.
    std::vector<MapDrawCell> draw_cells;
    void prepare_draw_order();
    template<class Visit> void for_each_visible_tile(MapProjectionRect viewport, MapProjectionPoint art_overhang, Visit &&visit) const;
    int32_t layer = 1;
    int32_t parent = -1;
    MapLayerKind kind = MapLayerKind::Tile;
    bool visible = true, locked = false;
    float opacity = 1;
    Vec2 offset{}, parallax{1, 1};
    uint32_t tint = 0xffffffffu;
    std::string blend_mode = "normal", metadata;

    void add_flags(TileRef tile, uint8_t flags);
    void add_flags(const std::vector<TileRef> &tiles, uint8_t flags);
    TileRef tile_at(Point cell) const;
    uint8_t transform_at(Point cell) const;
    bool stores_cell(Point cell) const;

    /// Prepared art is sparse and sorted by stable native ref; compositor handles layer attributes.
    void draw(Surface &dest, const std::vector<MapTileArt> &art, MapProjectionRect viewport,
              Point destination = {}, const TileFrameMap *frames = nullptr) const;
    void draw(Surface &dest, Surface &atlas, MapProjectionRect viewport, Point destination = {},
              const TileFrameMap *frames = nullptr) const;
    void mipmap_texture_span(Surface *dest, Point start, uint16_t count, Surface *sprites, Vec2 world_start, Vec2 world_end);
    void texture_span(Surface *dest, Point start, uint16_t count, Surface *sprites, Vec2 world_start, Vec2 world_end, uint8_t mipmap_index = 0);
  };

  struct Map {
    Rect bounds;
    MapProjection projection;
    MapRenderOrder render_order = MapRenderOrder::RightDown;
    bool infinite = false;
    /// Prepared maximum art size/offset/rotation reach for culling.
    MapProjectionPoint art_overhang{};
    std::string metadata;
    std::vector<MapTileset> tilesets;
    std::map<std::string, MapLayer> layers;
    std::vector<std::string> layer_order;
    std::vector<uint8_t> flags;

    explicit Map(Rect bounds);
    bool set_tile_size(int size);
    bool set_cell_size(Size size);
    int tile_size() const { return projection.cell_width; }
    Size cell_size() const { return {projection.cell_width, projection.cell_height}; }
    Rect pixel_bounds() const;
    Size pixel_size() const { return pixel_bounds().size(); }
    Point cell_at(Point pixel) const { return projection.pick(double(pixel.x), double(pixel.y)); }
    Rect cell_rect(Point cell) const { return projection.cell_rect(cell); }
    Vec2 cell_center(Point cell) const { return projection.cell_center(cell); }
    Vec2 cell_to_world(Vec2 cell) const { return projection.cell_to_world(cell); }
    Vec2 world_to_cell(Vec2 world) const { return projection.world_to_cell(world); }
    MapProjectionPoint logical_to_world_precise(MapProjectionPoint logical) const {
      return projection.cell_to_world_precise(logical.x / projection.cell_width, logical.y / projection.cell_height);
    }
    MapProjectionPoint world_to_logical_precise(MapProjectionPoint world) const {
      const auto cell = projection.world_to_cell_precise(world.x, world.y);
      return {cell.x * projection.cell_width, cell.y * projection.cell_height};
    }
    Vec2 logical_to_world(Vec2 logical) const {
      const auto p = logical_to_world_precise(logical);
      return Vec2(float(p.x), float(p.y));
    }
    Vec2 world_to_logical(Vec2 world) const {
      const auto p = world_to_logical_precise(world);
      return Vec2(float(p.x), float(p.y));
    }
    MapCellBounds visible_cells(MapProjectionRect viewport, MapProjectionPoint art_overhang = {}, MapProjectionPoint anchor_offset = {}) const;

    void add_layer(std::string name, std::vector<TileRef> tiles);
    int32_t tile_index(Point cell) const;
    uint8_t get_flags(Point cell) const;
    bool has_flag(Point cell, uint8_t flags) const;
    void tiles_in_rect(Rect viewport, std::function<void(Point)> visit);
    bool set_tile(const std::string &layer, Point cell, TileRef tile, uint8_t transform = 0);
  };

  struct MapCodecLimits {
    static constexpr std::size_t max_bytes = 64u * 1024 * 1024;
    static constexpr uint32_t max_cells = 4u * 1024 * 1024, max_layers = 4096,
                              max_chunks = 65536, max_tilesets = 4096, max_text = 4u * 1024 * 1024;
  };

  /// Reads native BTMP v1/v2/v3. Malformed assets never produce a partial map.
  std::unique_ptr<Map> load_tiled_map(const uint8_t *data, std::size_t size);
  /// Writes native BTMP v3, or an empty vector for invalid/resource-exhausting input.
  std::vector<uint8_t> write_map(const Map &map);
  Rect map_tile_rect(const MapProjection &projection, Point cell, Size art_size, Point offset = {});
  MapProjectionPoint map_art_pivot(MapProjectionPoint box_size, MapProjectionPoint art_size,
                                    MapProjectionPoint alignment, MapProjectionPoint offset = {});
  MapProjectionPoint map_tile_position(const MapProjection &projection, Point cell, MapProjectionPoint art_size,
                                        MapProjectionPoint offset = {}, MapProjectionPoint box_size = {});
  MapProjectionPoint map_art_overhang(MapProjectionPoint art_size, MapProjectionPoint offset = {}, MapProjectionPoint box_size = {});
  /// Raw straight-alpha sample hook; caller owns shading/compositing and destination alpha/mask.
  using MapArtPixelWriter = void (*)(void *, Surface &, Point, Pen);
  void draw_map_art(Surface &dest, const MapTileArt &art, MapProjectionPoint anchor, MapProjectionPoint pivot,
                    MapProjectionPoint draw_size, uint8_t transform, bool hexagonal, double degrees = 0, double scale = 1,
                    MapArtPixelWriter writer = nullptr, void *writer_context = nullptr);
  /// Borrows the second-line native association; caller validates scene syntax and project path.
  std::string_view scene_map_path(std::string_view scene);
}

#include "map_texture.hpp"
#include "map_draw.hpp"
