#pragma once

#include <cstdint>
#include <limits>

namespace blit {
  /// @brief A native tile reference: 1-based across a map's tilesets; 0 means an empty cell.
  using TileRef = uint32_t;
  /// @brief Cell size in pixels used when a map does not give one.
  inline constexpr int default_tile_size = 8;
  /// @brief Largest accepted cell size in pixels.
  inline constexpr int max_tile_size = 65535;
  /// @brief Largest TileRef value.
  inline constexpr TileRef max_tile_ref = 0xffffffffu;

  /// @brief An immutable, borrowed animation lookup: maps a base tile to the frame to draw at `elapsed_ms`.
  /// With no `resolve` function every tile maps to itself, without a table or allocation.
  struct TileFrameMap {
    /// @brief Passed to `resolve`; owned by the caller.
    const void *context = nullptr;
    /// @brief Animation clock in milliseconds.
    uint64_t elapsed_ms = 0;
    /// @brief Function that returns the frame for a tile at a time; nullptr means no animation.
    TileRef (*resolve)(const void *, TileRef, uint64_t) = nullptr;
    /// @brief The tile to draw in place of `ref` at `elapsed_ms`.
    TileRef operator[](TileRef ref) const { return resolve ? resolve(context, ref, elapsed_ms) : ref; }
  };

  /// @brief Test a cell size.
  /// @return true for 1 to max_tile_size.
  constexpr bool valid_tile_size(int size) { return size > 0 && size <= max_tile_size; }

  /// @brief Count the square cells in an image.
  /// @param width Image width in pixels.
  /// @param height Image height in pixels.
  /// @param size Cell size in pixels.
  /// @return Columns times rows, or 0 when the size is invalid, does not divide the image exactly, or the count overflows.
  constexpr int atlas_tile_count(int width, int height, int size) {
    if(!valid_tile_size(size) || width <= 0 || height <= 0 || width % size || height % size)
      return 0;
    const int columns = width / size, rows = height / size;
    return columns > (std::numeric_limits<int>::max)() / rows ? 0 : columns * rows;
  }
}
