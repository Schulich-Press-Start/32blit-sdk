#pragma once

#include <cstdint>
#include <limits>

namespace blit {
  using TileRef = uint32_t;
  inline constexpr int default_tile_size = 8;
  inline constexpr int max_tile_size = 65535;
  inline constexpr TileRef max_tile_ref = 0xffffffffu;

  // An immutable, borrowed animation lookup. Identity needs no table or allocation.
  struct TileFrameMap {
    const void *context = nullptr;
    uint64_t elapsed_ms = 0;
    TileRef (*resolve)(const void *, TileRef, uint64_t) = nullptr;
    TileRef operator[](TileRef ref) const { return resolve ? resolve(context, ref, elapsed_ms) : ref; }
  };

  constexpr bool valid_tile_size(int size) { return size > 0 && size <= max_tile_size; }

  constexpr int atlas_tile_count(int width, int height, int size) {
    if(!valid_tile_size(size) || width <= 0 || height <= 0 || width % size || height % size)
      return 0;
    const int columns = width / size, rows = height / size;
    return columns > (std::numeric_limits<int>::max)() / rows ? 0 : columns * rows;
  }
}
