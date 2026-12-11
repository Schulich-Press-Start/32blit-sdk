#pragma once

#include "terrain_tiles.hpp"
#include "../32blit/types/tile_geometry.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <charconv>
#include <string_view>
#include <system_error>
#include <vector>

namespace editor {
  /// A rectangle of one-based atlas tile IDs in row-major order; 0 erases.
  struct TileStamp {
    int width = 1, height = 1;
    std::vector<blit::TileRef> tiles{0};

    static TileStamp single(blit::TileRef tile) { return {1, 1, {tile}}; }
    bool is_single() const { return width == 1 && height == 1; }
    blit::TileRef at(int x, int y) const { return tiles[size_t(y) * width + x]; }
    /// Tile for a map cell when the stamp repeats from the anchor in both directions.
    blit::TileRef repeated(int64_t dx, int64_t dy) const {
      const int x = int(((dx % width) + width) % width), y = int(((dy % height) + height) % height);
      return at(x, y);
    }
  };

  /// The stamp for a dragged atlas rectangle (corners in any order, in cells).
  /// Cells past the last tile of a partial final row become 0. Returns a 1x1
  /// eraser if the rectangle misses the atlas.
  inline TileStamp atlas_stamp(int columns, int count, int x0, int y0, int x1, int y1) {
    if(columns <= 0 || count <= 0) return {};
    const int rows = (count + columns - 1) / columns;
    const int left = std::clamp(std::min(x0, x1), 0, columns - 1), right = std::clamp(std::max(x0, x1), 0, columns - 1);
    const int top = std::clamp(std::min(y0, y1), 0, rows - 1), bottom = std::clamp(std::max(y0, y1), 0, rows - 1);
    TileStamp stamp{right - left + 1, bottom - top + 1, {}};
    stamp.tiles.reserve(size_t(stamp.width) * stamp.height);
    for(int y = top; y <= bottom; ++y)
      for(int x = left; x <= right; ++x) {
        const int id = y * columns + x + 1;
        stamp.tiles.push_back(id <= count ? blit::TileRef(id) : 0);
      }
    return stamp;
  }

  /// The stamp copied from a map rectangle; null transforms mean identity.
  /// Transformed cells copy their tile ID only.
  inline TileStamp map_stamp(const blit::TileRef *tiles, int width, int height, int x0, int y0, int x1, int y1) {
    if(!tiles || width <= 0 || height <= 0) return {};
    const int left = std::clamp(std::min(x0, x1), 0, width - 1), right = std::clamp(std::max(x0, x1), 0, width - 1);
    const int top = std::clamp(std::min(y0, y1), 0, height - 1), bottom = std::clamp(std::max(y0, y1), 0, height - 1);
    TileStamp stamp{right - left + 1, bottom - top + 1, {}};
    stamp.tiles.reserve(size_t(stamp.width) * stamp.height);
    for(int y = top; y <= bottom; ++y)
      for(int x = left; x <= right; ++x) stamp.tiles.push_back(tiles[size_t(y) * width + x]);
    return stamp;
  }

  /// Visit the cells one dab covers, clipped to the map: fn(cell index, tile).
  /// The stamp's top-left lands on the anchor cell.
  template<class F> void visit_stamp(const TileStamp &stamp, int width, int height, int anchor_x, int anchor_y, F &&fn) {
    for(int y = 0; y < stamp.height; ++y)
      for(int x = 0; x < stamp.width; ++x) {
        const int cx = anchor_x + x, cy = anchor_y + y;
        if(cx >= 0 && cy >= 0 && cx < width && cy < height) fn(size_t(cy) * width + cx, stamp.at(x, y));
      }
  }

  /// A pencil stroke repeats a multi-tile stamp on a grid that starts at the
  /// stroke's first cell, so overlapping dabs never shear a stamp apart.
  inline void stroke_anchor(const TileStamp &stamp,int64_t start_x,int64_t start_y,int64_t x,int64_t y,int64_t &anchor_x,int64_t &anchor_y) {
    const auto snap=[](int64_t value,int64_t start,int64_t size) {
      const int64_t offset=value-start;
      return start+(offset>=0?offset/size:-((-offset+size-1)/size))*size;
    };
    anchor_x = snap(x, start_x, stamp.width);
    anchor_y = snap(y, start_y, stamp.height);
  }

  /// Visit a rectangle (corners in any order) clipped to the map, repeating the
  /// stamp from its top-left corner: fn(cell index, tile).
  template<class F> void visit_rectangle(const TileStamp &stamp, int width, int height, int x0, int y0, int x1, int y1, F &&fn) {
    if(width <= 0 || height <= 0) return;
    const int left = std::min(x0, x1), top = std::min(y0, y1);
    const int right = std::min(std::max(x0, x1), width - 1), bottom = std::min(std::max(y0, y1), height - 1);
    for(int y = std::max(top, 0); y <= bottom; ++y)
      for(int x = std::max(left, 0); x <= right; ++x)
        fn(size_t(y) * width + x, stamp.repeated(x - left, y - top));
  }

  /// Visit the four-connected region of cells matching the start cell's tile and
  /// transform, repeating the stamp from the start cell: fn(cell index, tile).
  /// Null transforms mean identity. Uses caller storage for the work queue.
  template<class F> void visit_flood(const blit::TileRef *tiles, const uint8_t *transforms, int width, int height,
                                     int start_x, int start_y, const TileStamp &stamp,
                                     std::vector<uint32_t> &queue, std::vector<uint8_t> &seen, F &&fn) {
    if(!tiles || width <= 0 || height <= 0 || start_x < 0 || start_y < 0 || start_x >= width || start_y >= height) return;
    const size_t cells = size_t(width) * height;
    seen.assign(cells, 0);
    queue.clear();
    const size_t start = size_t(start_y) * width + start_x;
    const blit::TileRef tile = tiles[start];const uint8_t transform = transforms ? transforms[start] : 0;
    const auto matches = [&](size_t cell) {
      return !seen[cell] && tiles[cell] == tile && (transforms ? transforms[cell] : 0) == transform;
    };
    queue.push_back(uint32_t(start));
    seen[start] = 1;
    for(size_t head = 0; head < queue.size(); ++head) {
      const size_t cell = queue[head];
      const int x = int(cell % width), y = int(cell / width);
      fn(cell, stamp.repeated(x - start_x, y - start_y));
      const auto push = [&](int nx, int ny) {
        if(nx < 0 || ny < 0 || nx >= width || ny >= height) return;
        const size_t next = size_t(ny) * width + nx;
        if(matches(next)) { seen[next] = 1; queue.push_back(uint32_t(next)); }
      };
      push(x + 1, y); push(x - 1, y); push(x, y + 1); push(x, y - 1);
    }
  }

  /// Exact tag combinations the paint planner can ask for, over the set's colors.
  /// Painting can produce every combination, including Mixed sets' corners that
  /// differ from both neighboring edges, which a 47-tile "blob" layout leaves out.
  /// With `empty_neighbors`, combinations mixing a color with 0 (unpainted) count
  /// too; the all-zero combination is always the empty map cell. Sets with more
  /// than `terrain_coverage_limit` combinations are not counted.
  struct TerrainCoverage {
    bool counted = false;
    size_t required = 0, covered = 0;
    // At most `missing_limit`, in counting order.
    std::vector<std::array<uint8_t, 8>> missing;
  };
  // 3^8: Mixed with two colors and empty neighbors.
  constexpr unsigned terrain_coverage_limit = 6561;

  inline TerrainCoverage terrain_coverage(const sdk::TerrainSet &set, bool empty_neighbors, size_t missing_limit = 64) {
    TerrainCoverage result;
    if(set.colors.empty()) return result;
    const unsigned first = empty_neighbors ? 0 : 1, values = unsigned(set.colors.size()) + 1 - first;
    std::array<unsigned, 8> slots{};
    unsigned active = 0;
    for(unsigned slot = 0; slot < 8; ++slot)
      if(sdk::terrain_slot_active(set.kind, slot)) slots[active++] = slot;
    unsigned total = 1;
    for(unsigned i = 0; i < active; ++i) {
      if(total > terrain_coverage_limit / values) return result;
      total *= values;
    }
    result.counted = true;
    for(unsigned code = 0; code < total; ++code) {
      std::array<uint8_t, 8> signature{};
      unsigned rest = code;
      for(unsigned i = 0; i < active; ++i) {
        signature[slots[i]] = uint8_t(first + rest % values);
        rest /= values;
      }
      if(signature == std::array<uint8_t, 8>{}) continue;
      ++result.required;
      const bool found = std::any_of(set.tiles.begin(), set.tiles.end(), [&](const auto &tile) { return tile.colors == signature; });
      if(found) ++result.covered;
      else if(result.missing.size() < missing_limit) result.missing.push_back(signature);
    }
    return result;
  }

  /// One tag zone of a tile, in tile units (0..1, y down), corners clockwise.
  /// Corner sets use quadrants, Edge sets triangles meeting at the center, and
  /// Mixed sets a 3x3 grid whose center holds no tag.
  struct TerrainZoneShape {
    unsigned count = 0;
    std::array<std::array<float, 2>, 4> points{};
    // Slot across the edge from point i to i+1; -1 is the tile edge or center.
    std::array<int, 4> neighbor{{-1, -1, -1, -1}};
  };

  inline TerrainZoneShape terrain_zone_shape(sdk::TerrainKind kind, unsigned slot) {
    TerrainZoneShape shape;
    if(slot > 7 || !sdk::terrain_slot_active(kind, slot)) return shape;
    if(kind == sdk::TerrainKind::Edge) {
      constexpr float corners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
      // top, right, bottom, left
      const unsigned side = slot / 2;
      shape.count = 3;
      shape.points = {{{corners[side][0], corners[side][1]}, {corners[(side + 1) % 4][0], corners[(side + 1) % 4][1]}, {.5f, .5f}}};
      shape.neighbor = {{-1, int((slot + 2) % 8), int((slot + 6) % 8), -1}};
      return shape;
    }
    const bool mixed = kind == sdk::TerrainKind::Mixed;
    const int size = mixed ? 3 : 2;
    static constexpr int corner_grid[2][2] = {{7, 1}, {5, 3}};
    static constexpr int mixed_grid[3][3] = {{7, 0, 1}, {6, -1, 2}, {5, 4, 3}};
    const auto at = [&](int row, int column) {
      if(row < 0 || column < 0 || row >= size || column >= size) return -1;
      return mixed ? mixed_grid[row][column] : corner_grid[row][column];
    };
    for(int row = 0; row < size; ++row)
      for(int column = 0; column < size; ++column) {
        if(at(row, column) != int(slot)) continue;
        const float left = float(column) / size, top = float(row) / size;
        const float right = float(column + 1) / size, bottom = float(row + 1) / size;
        shape.count = 4;
        shape.points = {{{left, top}, {right, top}, {right, bottom}, {left, bottom}}};
        shape.neighbor = {{at(row - 1, column), at(row, column + 1), at(row + 1, column), at(row, column - 1)}};
      }
    return shape;
  }

  /// Outline a zone's edge where it meets the tile edge, the Mixed center, or another color,
  /// so same-colored zones read as one region.
  inline bool terrain_zone_outlined(const TerrainZoneShape &shape, unsigned edge, const std::array<uint8_t, 8> &colors, unsigned slot) {
    const int across = shape.neighbor[edge];
    return across < 0 || colors[unsigned(across)] != colors[slot];
  }

  /// Tag tiles from their pixels: each terrain color's representative tile gives
  /// its average opaque color, and each active slot of each listed tile takes the
  /// nearest one. A slot sampled where fewer than half the pixels are opaque
  /// becomes 0 (no terrain). Corners sample the outer third of the tile at that
  /// corner; edges the middle third of that side. `rgba` is a straight-alpha atlas
  /// whose color key has already cleared alpha. Tiles that come out all 0 are omitted.
  struct TerrainDetection {
    std::vector<sdk::TerrainTile> tiles;
    std::string error;
  };

  inline TerrainDetection detect_terrain_tags(const uint8_t *rgba, int width, int height, int tile_size,
                                              const sdk::TerrainSet &set, const std::vector<blit::TileRef> &cells) {
    TerrainDetection result;
    const int columns = tile_size > 0 ? width / tile_size : 0, rows = tile_size > 0 ? height / tile_size : 0;
    if(!rgba || columns <= 0 || rows <= 0) {
      result.error = "The tileset image has no whole tiles.";
      return result;
    }
    const int count = columns * rows;
    struct Average { double r = 0, g = 0, b = 0; size_t opaque = 0, pixels = 0; };
    const auto average = [&](blit::TileRef cell, int x0, int y0, int x1, int y1) {
      Average sum;
      const int left = (cell - 1) % columns * tile_size, top = (cell - 1) / columns * tile_size;
      for(int y = top + y0; y < top + y1; ++y)
        for(int x = left + x0; x < left + x1; ++x) {
          const uint8_t *p = rgba + (size_t(y) * width + x) * 4;
          ++sum.pixels;
          if(p[3] < 128) continue;
          sum.r += p[0]; sum.g += p[1]; sum.b += p[2];
          ++sum.opaque;
        }
      if(sum.opaque) { sum.r /= double(sum.opaque); sum.g /= double(sum.opaque); sum.b /= double(sum.opaque); }
      return sum;
    };
    std::vector<Average> references;
    for(const auto &color : set.colors) {
      if(!color.cell || color.cell > count) {
        result.error = "Set a representative tile for '" + color.name + "' first.";
        return result;
      }
      references.push_back(average(color.cell, 0, 0, tile_size, tile_size));
      if(!references.back().opaque) {
        result.error = "The representative tile for '" + color.name + "' is fully transparent.";
        return result;
      }
    }
    if(references.empty()) {
      result.error = "Add a terrain color first.";
      return result;
    }
    static constexpr int column_of[8] = {1, 2, 2, 2, 1, 0, 0, 0}, row_of[8] = {0, 0, 1, 2, 2, 2, 1, 0};
    const auto third = [tile_size](int index) { return index * tile_size / 3; };
    for(const auto cell : cells) {
      if(!cell || cell > count) continue;
      sdk::TerrainTile tile{cell, {}};
      for(unsigned slot = 0; slot < 8; ++slot) {
        if(!sdk::terrain_slot_active(set.kind, slot)) continue;
        const auto sample = average(cell, third(column_of[slot]), third(row_of[slot]),
                                    third(column_of[slot] + 1), third(row_of[slot] + 1));
        if(sample.opaque * 2 < sample.pixels) continue;
        double best = 0;
        for(size_t i = 0; i < references.size(); ++i) {
          const auto &ref = references[i];
          const double distance = (sample.r - ref.r) * (sample.r - ref.r) + (sample.g - ref.g) * (sample.g - ref.g) +
                                  (sample.b - ref.b) * (sample.b - ref.b);
          if(!tile.colors[slot] || distance < best) { best = distance; tile.colors[slot] = uint8_t(i + 1); }
        }
      }
      if(std::any_of(tile.colors.begin(), tile.colors.end(), [](uint8_t id) { return id != 0; })) result.tiles.push_back(tile);
    }
    return result;
  }

  constexpr const char *terrain_slot_name(unsigned slot) {
    constexpr const char *names[8] = {"top", "top-right", "right", "bottom-right", "bottom", "bottom-left", "left", "top-left"};
    return slot < 8 ? names[slot] : "";
  }

  /// Name of tag ID 0, an untagged corner or edge, used by every tag list, tooltip and menu.
  inline constexpr std::string_view no_terrain_name = "No terrain";

  /// Name of one tag ID of a set: the terrain's name, or `no_terrain_name` for 0 and IDs past the set.
  inline std::string_view terrain_color_name(const sdk::TerrainSet &set, uint8_t id) {
    return id && id <= set.colors.size() ? std::string_view(set.colors[id - 1].name) : no_terrain_name;
  }

  /// A "#rrggbb" display colour as 0xRRGGBB; any other text gives `fallback`.
  inline uint32_t terrain_rgb(std::string_view hex, uint32_t fallback) {
    uint32_t rgb = 0;
    if(hex.size() != 7 || hex[0] != '#') return fallback;
    const auto [end, error] = std::from_chars(hex.data() + 1, hex.data() + hex.size(), rgb, 16);
    return error == std::errc() && end == hex.data() + hex.size() ? rgb : fallback;
  }

  /// Default colours for new terrains, in the order they are handed out. Each is light enough that its
  /// see-through tag tint keeps the tile art readable, and they are far apart in hue so tags stay distinct.
  inline constexpr std::array<std::string_view, 8> terrain_palette = {
    "#5ce65c", "#e8a050", "#80eeff", "#ff80c0", "#f0e060", "#b090ff", "#ff7f6a", "#60e0b0"};

  /// Colour for the next terrain added to a set: the first palette colour no terrain in the set uses
  /// (compared as RGB, so case does not matter). Once every palette colour is taken, the palette repeats
  /// from the set's size so consecutive terrains still differ.
  inline std::string next_terrain_color(const sdk::TerrainSet &set) {
    for(const auto color : terrain_palette) {
      const uint32_t rgb = terrain_rgb(color, 0);
      if(std::none_of(set.colors.begin(), set.colors.end(), [&](const auto &used) { return terrain_rgb(used.color, ~0u) == rgb; }))
        return std::string(color);
    }
    return std::string(terrain_palette[set.colors.size() % terrain_palette.size()]);
  }

  /// "top-left Grass, top-right Dirt, ..." for the set's active slots, clockwise from top-left.
  inline std::string describe_terrain_tags(const sdk::TerrainSet &set, const std::array<uint8_t, 8> &colors) {
    static constexpr unsigned order[8] = {7, 0, 1, 2, 3, 4, 5, 6};
    std::string text;
    for(const unsigned slot : order) {
      if(!sdk::terrain_slot_active(set.kind, slot)) continue;
      if(!text.empty()) text += ", ";
      text += terrain_slot_name(slot);
      text += ' ';
      text += terrain_color_name(set, colors[slot]);
    }
    return text;
  }
}
