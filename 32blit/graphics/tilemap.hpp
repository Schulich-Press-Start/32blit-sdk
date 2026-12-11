#pragma once

#include <cstdint>

#include "../32blit.hpp"
#include "../types/size.hpp"
#include "../types/point.hpp"
#include "../types/mat3.hpp"

namespace blit {

  /// @brief Bits of TMX::flags.
  enum TMXFlags {
    /// Tile data is 16-bit (not supported by TileMap::load_tmx)
    TMX_16Bit      = (1 << 0),
    /// Transform data is included after the tile data
    TMX_Transforms = (1 << 1)
  };

  /// @brief Header of a tile map packed by the asset tools with the `output_struct` option.
  #pragma pack(push,1)
  struct TMX {
      /// Magic bytes, "MTMX".
      char head[4];
      /// Size of this header in bytes.
      uint16_t header_length;
      /// TMXFlags bits.
      uint16_t flags;
      /// Tile index that means "no tile".
      uint16_t empty_tile;
      /// Map width in tiles.
      uint16_t width;
      /// Map height in tiles.
      uint16_t height;
      /// Number of layers.
      uint16_t layers;
      /// Tile indices for every layer, then optional transforms for every layer.
      uint8_t data[];
  };
  #pragma pack(pop)


  /// @brief A legacy grid of 8x8 tiles with optional per-tile transforms, drawn from a sprite sheet.
  ///
  /// Map sizes must be powers of two. New games built with the editor use the native map format
  /// (blit::Map and the World module) instead.
  struct TileMap {
    /// Map size in tiles.
    Size          bounds;

    /// One tile index per cell.
    uint8_t      *tiles;
    /// One SpriteTransform bit set per cell, or nullptr.
    uint8_t      *transforms;
    /// Sheet holding the tile art.
    Surface  *sprites;
    /// Transform applied when drawing (used for scrolling, scaling and rotation).
    Mat3          transform = Mat3::identity();

    /// @brief What to draw outside the map bounds.
    enum {
      /// Draw nothing.
      NONE = 0,
      /// Repeat the map infinitely.
      REPEAT = 1,
      /// Use default_tile_id.
      DEFAULT_FILL = 2,
      /// Repeat the tiles at the edge.
      CLAMP_TO_EDGE = 3,
    } repeat_mode = NONE;
    /// Tile used outside the map when repeat_mode is DEFAULT_FILL.
    uint8_t       default_tile_id;

    /// Tile index that is not drawn, or -1 to draw every index.
    int empty_tile_id = -1;

    /// @brief Options for load_tmx().
    enum LoadFlags {
      /// Copy tile data to the heap instead of pointing into the asset.
      copy_tiles = (1 << 0),
      /// Copy transform data to the heap instead of pointing into the asset.
      copy_transforms = (1 << 1)
    };

    TileMap(uint8_t *tiles, uint8_t *transforms, Size bounds, Surface *sprites);

    /// @brief Create a tile map from one layer of a packed TMX asset.
    /// @param asset The packed map, starting with a TMX header.
    /// @param sprites Sheet holding the tile art.
    /// @param layer Which layer to load.
    /// @param flags LoadFlags; without copying, the map points into `asset`, which must outlive it.
    /// @return A heap-allocated map, or nullptr for a bad header, 16-bit tiles or a size that is not a power of two.
    static TileMap *load_tmx(const uint8_t *asset, Surface *sprites, int layer = 0, int flags = copy_tiles | copy_transforms);

    /// @brief Index into `tiles` for a cell, following repeat_mode outside the map.
    /// @return The index, or -1 for an outside cell when repeat_mode is NONE.
    // __attribute__((always_inline));
    inline int32_t offset(const Point &p) {return offset(p.x, p.y);}
    // __attribute__((always_inline));
    int32_t offset(int16_t x, int16_t y);
    // __attribute__((always_inline));
    uint8_t tile_at(const Point &p);
    // __attribute__((always_inline));
    uint8_t transform_at(const Point &p);

    void draw(Surface *dest, Rect viewport, std::function<Mat3(uint8_t)> scanline_callback = nullptr);

  //  void mipmap_texture_span(surface *dest, point s, uint16_t c, vec2 swc, vec2 ewc);
    void texture_span(Surface *dest, Point s, unsigned int c, Vec2 swc, Vec2 ewc);
  };

}
