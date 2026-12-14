#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string_view>
#include <string>
#include <type_traits>
#include <map>
#include <vector>
#include <functional>

#include "../graphics/surface.hpp"
#include "map_projection.hpp"

namespace blit {
  struct Map;
  /// @brief What a layer holds: tile cells, a single image, placed objects, or child layers.
  enum class MapLayerKind : uint8_t { Tile, Image, Object, Group };
  /// @brief Order in which orthogonal cells are drawn: start corner and direction (RightDown starts top-left).
  enum class MapRenderOrder : uint8_t { RightDown, RightUp, LeftDown, LeftUp };

  /// @brief A rectangle of stored cells in a sparse (infinite) layer.
  struct MapChunk {
    /// @brief Cells covered, in cell coordinates.
    Rect bounds;
    /// @brief Tile refs in row-major order, one per cell; 0 is empty.
    std::vector<TileRef> tiles;
    /// @brief Transform bits per cell (bit 0 swaps x and y, bit 1 flips vertically, bit 2 flips horizontally).
    std::vector<uint8_t> transforms;
    /// Derived gameplay flags, not serialized cell data.
    std::vector<uint8_t> flags;
  };

  /// @brief A range of tile refs that belongs to one tileset asset.
  struct MapTileset {
    /// @brief First tile ref of the range.
    TileRef first_ref = 1;
    /// @brief Number of refs in the range; a tileset with 0 accepts no refs in set_tile.
    uint32_t tile_count = 0;
    /// @brief Path of the tileset asset.
    std::string source;
    /// @brief Free-form text stored with the tileset.
    std::string metadata;
  };

  /// @brief Prepared art for one tile ref, used by MapLayer::draw.
  struct MapTileArt {
    /// @brief Image holding the art.
    Surface *surface = nullptr;
    /// @brief Rectangle of the art inside surface.
    Rect source;
    /// @brief Drawing offset in pixels.
    MapProjectionPoint offset{};
    /// @brief Drawn size in pixels; zero uses the source size.
    MapProjectionPoint draw_size{};
    /// @brief Tile ref this art draws. Art lists are sorted by ref.
    TileRef ref = 0;
    /// @brief Size of the box the art is aligned in; zero uses the art size.
    MapProjectionPoint box_size{};
  };

  /// @brief One cell in a layer's prepared back-to-front draw order.
  struct MapDrawCell {
    /// @brief Cell coordinates.
    Point cell;
    /// @brief Chunk index, or UINT32_MAX for the layer's dense tiles.
    uint32_t chunk;
    /// @brief Index of the cell inside its chunk or dense tile array.
    uint32_t index;
    /// @brief Sort key: the bottom of the projected cell in world pixels.
    double depth;
  };

  /// @brief One layer of a Map. Tile layers store cells densely (tiles, covering Map::bounds) or in chunks.
  struct MapLayer {
    /// @brief The map that owns this layer.
    Map *map = nullptr;
    /// @brief Display name.
    std::string name;
    /// @brief Dense tile refs over Map::bounds in row-major order; 0 is empty.
    std::vector<TileRef> tiles;
    /// @brief Transform bits for each entry of tiles.
    std::vector<uint8_t> transforms;
    /// @brief Sparse cell storage, used by infinite maps.
    std::vector<MapChunk> chunks;
    /// Prepared only for nonorthogonal or sparse maps, independent of mutable tile refs.
    std::vector<MapDrawCell> draw_cells;
    /// @brief Rebuild draw_cells after changing the projection, render order or chunk layout.
    void prepare_draw_order();
    /// @brief Call `visit(Point cell, TileRef ref, uint8_t transform, Rect cell_rect)` for each non-empty
    /// cell that may be visible, in draw order. Only Tile layers visit anything.
    /// @param viewport Visible area in world pixels.
    /// @param art_overhang How far tile art can reach outside its cell, in pixels.
    /// @param visit Callback for each cell.
    template<class Visit> void for_each_visible_tile(MapProjectionRect viewport, MapProjectionPoint art_overhang, Visit &&visit) const;
    /// @brief Layer number used for ordering.
    int32_t layer = 1;
    /// @brief Index of the parent group layer, or -1 for none.
    int32_t parent = -1;
    /// @brief What the layer holds.
    MapLayerKind kind = MapLayerKind::Tile;
    /// @brief Draw the layer.
    bool visible = true;
    /// @brief Editor lock; drawing ignores it.
    bool locked = false;
    /// @brief Opacity from 0 to 1, applied by the compositor.
    float opacity = 1;
    /// @brief Drawing offset in pixels.
    Vec2 offset{};
    /// @brief Scroll factor relative to the camera; 1 scrolls with the map.
    Vec2 parallax{1, 1};
    /// @brief Tint colour as 0xAARRGGBB; white is no tint.
    uint32_t tint = 0xffffffffu;
    /// @brief Blend mode name used by the compositor.
    std::string blend_mode = "normal";
    /// @brief Free-form text stored with the layer.
    std::string metadata;

    /// @brief OR `flags` into the map flags of every cell that holds `tile`.
    void add_flags(TileRef tile, uint8_t flags);
    /// @brief OR `flags` into the map flags of every cell that holds any of `tiles`.
    void add_flags(const std::vector<TileRef> &tiles, uint8_t flags);
    /// @brief Tile ref at a cell.
    /// @return 0 when the cell is empty or not stored.
    TileRef tile_at(Point cell) const;
    /// @brief Transform bits at a cell.
    /// @return 0 when the cell is not stored.
    uint8_t transform_at(Point cell) const;
    /// @brief Test whether the layer has storage for a cell (its dense area or a chunk).
    bool stores_cell(Point cell) const;

    /// Prepared art is sparse and sorted by stable native ref; compositor handles layer attributes.
    void draw(Surface &dest, const std::vector<MapTileArt> &art, MapProjectionRect viewport,
              Point destination = {}, const TileFrameMap *frames = nullptr) const;
    /// @brief Draw the visible cells from an atlas of cell-sized tiles (ref 1 is the top-left tile).
    /// @param dest Target surface.
    /// @param atlas Tile atlas whose size is a multiple of the cell size.
    /// @param viewport Visible area in world pixels.
    /// @param destination Where the viewport's top-left corner lands on dest.
    /// @param frames Optional animation lookup applied to each ref.
    void draw(Surface &dest, Surface &atlas, MapProjectionRect viewport, Point destination = {},
              const TileFrameMap *frames = nullptr) const;
    /// @brief Like texture_span, but blends the two nearest mipmap levels of `sprites` for the span's scale.
    void mipmap_texture_span(Surface *dest, Point start, uint16_t count, Surface *sprites, Vec2 world_start, Vec2 world_end);
    /// @brief Draw one horizontal span of `count` pixels by sampling the layer between two world positions (Mode 7 style).
    /// @param dest Target surface.
    /// @param start First destination pixel.
    /// @param count Pixels to draw.
    /// @param sprites Tile atlas.
    /// @param world_start World position sampled at the first pixel.
    /// @param world_end World position sampled after the last pixel.
    /// @param mipmap_index Atlas mipmap level; the tile size is divided by 2 to this power.
    void texture_span(Surface *dest, Point start, uint16_t count, Surface *sprites, Vec2 world_start, Vec2 world_end, uint8_t mipmap_index = 0);
  };

  /// @brief A tile map with a projection, tilesets and named layers.
  struct Map {
    /// @brief Cell area of the map. Infinite maps can also store chunks outside it.
    Rect bounds;
    /// @brief How cells map to world pixels.
    MapProjection projection;
    /// @brief Draw order for orthogonal maps.
    MapRenderOrder render_order = MapRenderOrder::RightDown;
    /// @brief Layers store sparse chunks, and set_tile may add cells outside bounds.
    bool infinite = false;
    /// Prepared maximum art size/offset/rotation reach for culling.
    MapProjectionPoint art_overhang{};
    /// @brief Free-form text stored with the map.
    std::string metadata;
    /// @brief Tilesets in ref order.
    std::vector<MapTileset> tilesets;
    /// @brief Layers by key.
    std::map<std::string, MapLayer> layers;
    /// @brief Layer keys in drawing order.
    std::vector<std::string> layer_order;
    /// @brief Gameplay flags per cell of bounds, set with MapLayer::add_flags.
    std::vector<uint8_t> flags;

    /// @brief An empty map; flags are allocated for `bounds` when it is valid.
    explicit Map(Rect bounds);
    /// @brief Set square cells.
    /// @return false, leaving the map unchanged, when the size is invalid.
    bool set_tile_size(int size);
    /// @brief Set the cell size and rebuild prepared draw orders.
    /// @return false, leaving the map unchanged, when the size is invalid for the projection or bounds.
    bool set_cell_size(Size size);
    /// @brief Cell width in pixels.
    int tile_size() const { return projection.cell_width; }
    /// @brief Cell size in pixels.
    Size cell_size() const { return {projection.cell_width, projection.cell_height}; }
    /// @brief World pixel area covered by bounds, extended by stored chunks on infinite maps.
    Rect pixel_bounds() const;
    /// @brief Size of pixel_bounds().
    Size pixel_size() const { return pixel_bounds().size(); }
    /// @brief The cell under a world pixel.
    Point cell_at(Point pixel) const { return projection.pick(double(pixel.x), double(pixel.y)); }
    /// @brief World pixel bounding box of a cell.
    Rect cell_rect(Point cell) const { return projection.cell_rect(cell); }
    /// @brief World pixel centre of a cell.
    Vec2 cell_center(Point cell) const { return projection.cell_center(cell); }
    /// @brief Convert fractional cell coordinates to world pixels.
    Vec2 cell_to_world(Vec2 cell) const { return projection.cell_to_world(cell); }
    /// @brief Convert world pixels to fractional cell coordinates.
    Vec2 world_to_cell(Vec2 world) const { return projection.world_to_cell(world); }
    /// @brief Convert logical pixels (cell coordinates times cell size) to world pixels, in double precision.
    MapProjectionPoint logical_to_world_precise(MapProjectionPoint logical) const {
      return projection.cell_to_world_precise(logical.x / projection.cell_width, logical.y / projection.cell_height);
    }
    /// @brief Convert world pixels to logical pixels, in double precision.
    MapProjectionPoint world_to_logical_precise(MapProjectionPoint world) const {
      const auto cell = projection.world_to_cell_precise(world.x, world.y);
      return {cell.x * projection.cell_width, cell.y * projection.cell_height};
    }
    /// @brief Convert logical pixels to world pixels.
    Vec2 logical_to_world(Vec2 logical) const {
      const auto p = logical_to_world_precise(logical);
      return Vec2(float(p.x), float(p.y));
    }
    /// @brief Convert world pixels to logical pixels.
    Vec2 world_to_logical(Vec2 world) const {
      const auto p = world_to_logical_precise(world);
      return Vec2(float(p.x), float(p.y));
    }
    /// @brief Cells that may be visible in a viewport, clipped to bounds unless the map is infinite.
    /// @param viewport Visible area in world pixels.
    /// @param art_overhang How far art reaches outside its cell.
    /// @param anchor_offset Shift subtracted from the viewport before conversion.
    MapCellBounds visible_cells(MapProjectionRect viewport, MapProjectionPoint art_overhang = {}, MapProjectionPoint anchor_offset = {}) const;

    /// @brief Add or replace a dense tile layer covering bounds; new layers go to the end of layer_order.
    /// @param name Layer key and name.
    /// @param tiles Row-major refs, one per cell of bounds.
    void add_layer(std::string name, std::vector<TileRef> tiles);
    /// @brief Same as the TileRef overload for a `std::vector<uint8_t>` of 8-bit tile indices; converts once, when called.
    /// A template, so that a braced list such as `{1, 2}` still selects the TileRef overload instead of being ambiguous.
    template<typename Tiles, typename = std::enable_if_t<std::is_same_v<Tiles, std::vector<uint8_t>>>>
    void add_layer(std::string name, const Tiles &tiles) {
      add_layer(std::move(name), std::vector<TileRef>(tiles.begin(), tiles.end()));
    }
    /// @brief Row-major index of a cell inside bounds.
    /// @return -1 outside bounds.
    int32_t tile_index(Point cell) const;
    /// @brief Gameplay flags of a cell.
    /// @return 0 when no flags are set.
    uint8_t get_flags(Point cell) const;
    /// @brief Test whether a cell has any of `flags`.
    bool has_flag(Point cell, uint8_t flags) const;
    /// @brief Call `visit` for each cell that may be visible in a pixel viewport (stored chunk cells only on infinite maps).
    void tiles_in_rect(Rect viewport, std::function<void(Point)> visit);
    /// @brief Set one cell of a tile layer. On infinite maps, painting outside existing chunks adds a one-cell chunk.
    /// @param layer Layer key.
    /// @param cell Cell coordinates.
    /// @param tile Tile ref; must fall in a tileset range when tilesets are present. 0 clears the cell.
    /// @param transform Transform bits (up to 7, or 15 on hexagonal maps).
    /// @return false when the layer, cell, ref or transform is invalid, or a codec limit would be exceeded.
    bool set_tile(const std::string &layer, Point cell, TileRef tile, uint8_t transform = 0);
  };

  /// @brief Upper limits enforced when reading and writing maps.
  struct MapCodecLimits {
    /// @brief Largest encoded map in bytes.
    static constexpr std::size_t max_bytes = 64u * 1024 * 1024;
    /// @brief Most cells across all layers.
    static constexpr uint32_t max_cells = 4u * 1024 * 1024;
    /// @brief Most layers.
    static constexpr uint32_t max_layers = 4096;
    /// @brief Most chunks across all layers.
    static constexpr uint32_t max_chunks = 65536;
    /// @brief Most tilesets.
    static constexpr uint32_t max_tilesets = 4096;
    /// @brief Most bytes of text (names, paths, metadata).
    static constexpr uint32_t max_text = 4u * 1024 * 1024;
  };

  /// Reads native BTMP v1/v2/v3. Malformed assets never produce a partial map.
  std::unique_ptr<Map> load_tiled_map(const uint8_t *data, std::size_t size);
  /// Writes native BTMP v3, or an empty vector for invalid/resource-exhausting input.
  std::vector<uint8_t> write_map(const Map &map);
  /// @brief Pixel rectangle covered by bottom-aligned art drawn at a cell (centred on isometric maps).
  /// @return An empty rectangle for an empty art size.
  Rect map_tile_rect(const MapProjection &projection, Point cell, Size art_size, Point offset = {});
  /// @brief Pivot of art inside its alignment box, as a point in art pixels.
  /// @param box_size Alignment box; zero uses art_size.
  /// @param art_size Art size in pixels.
  /// @param alignment Fraction of the box (0, 0 is top-left; 0.5, 1 is bottom centre).
  /// @param offset Extra drawing offset.
  MapProjectionPoint map_art_pivot(MapProjectionPoint box_size, MapProjectionPoint art_size,
                                    MapProjectionPoint alignment, MapProjectionPoint offset = {});
  /// @brief Top-left world position of art drawn at a cell, bottom-aligned (centred on isometric maps).
  MapProjectionPoint map_tile_position(const MapProjection &projection, Point cell, MapProjectionPoint art_size,
                                        MapProjectionPoint offset = {}, MapProjectionPoint box_size = {});
  /// @brief Furthest art can reach outside its anchor, allowing for any rotation; used for culling.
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
