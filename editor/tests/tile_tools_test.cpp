#include "../tile_tools.hpp"
#include "check.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <vector>

namespace {

  using Cells = std::map<size_t,blit::TileRef>;

  void atlas_rectangles_become_stamps_in_any_drag_direction() {
    // A 4-column atlas holding 10 tiles: the last row has tiles 9 and 10 only.
    const auto stamp = editor::atlas_stamp(4, 10, 2, 1, 1, 0);
    CHECK(stamp.width == 2 && stamp.height == 2);
    CHECK((stamp.tiles == std::vector<blit::TileRef>{2, 3, 6, 7}));
    const auto partial = editor::atlas_stamp(4, 10, 1, 2, 3, 2);
    CHECK(partial.width == 3 && partial.height == 1);
    CHECK((partial.tiles == std::vector<blit::TileRef>{10, 0, 0})); // Past the last tile is empty, never a wrapped ID.
    const auto clamped = editor::atlas_stamp(4, 10, -5, -5, 0, 0);
    CHECK(clamped.is_single() && clamped.at(0, 0) == 1);
    CHECK(editor::atlas_stamp(0, 10, 0, 0, 1, 1).tiles == std::vector<blit::TileRef>{0});
  }

  void map_rectangles_copy_tiles_clipped_to_the_map() {
    const blit::TileRef tiles[] = {1, 2, 3,
                                 4, 5, 6};
    const auto stamp = editor::map_stamp(tiles, 3, 2, 2, 1, 1, -4);
    CHECK(stamp.width == 2 && stamp.height == 2);
    CHECK((stamp.tiles == std::vector<blit::TileRef>{2, 3, 5, 6}));
  }

  void dabs_place_the_stamp_top_left_on_the_anchor_and_clip() {
    const editor::TileStamp stamp{2, 2, {1, 2, 3, 4}};
    Cells cells;
    editor::visit_stamp(stamp, 3, 3, 2, 2, [&](size_t cell,blit::TileRef tile) { cells[cell] = tile; });
    CHECK((cells == Cells{{8, 1}})); // Only the top-left lands inside a 3x3 map.
    cells.clear();
    editor::visit_stamp(stamp, 3, 3, -1, 0, [&](size_t cell,blit::TileRef tile) { cells[cell] = tile; });
    CHECK((cells == Cells{{0, 2}, {3, 4}}));
  }

  void pencil_strokes_repeat_on_a_grid_from_the_first_cell() {
    const editor::TileStamp stamp{2, 3, {1, 2, 3, 4, 5, 6}};
    int64_t x=0,y=0;
    editor::stroke_anchor(stamp, 5, 5, 5, 5, x, y);
    CHECK(x == 5 && y == 5);
    editor::stroke_anchor(stamp, 5, 5, 6, 7, x, y);
    CHECK(x == 5 && y == 5); // Still inside the first footprint.
    editor::stroke_anchor(stamp, 5, 5, 7, 8, x, y);
    CHECK(x == 7 && y == 8);
    editor::stroke_anchor(stamp, 5, 5, 4, 4, x, y);
    CHECK(x == 3 && y == 2); // Left/up of the start snaps to the previous footprint, not toward zero.
  }

  void rectangles_repeat_the_stamp_from_their_top_left() {
    const editor::TileStamp stamp{2, 1, {7, 8}};
    Cells cells;
    editor::visit_rectangle(stamp, 4, 2, 3, 1, 1, 0, [&](size_t cell,blit::TileRef tile) { cells[cell] = tile; });
    CHECK((cells == Cells{{1, 7}, {2, 8}, {3, 7}, {5, 7}, {6, 8}, {7, 7}}));
    cells.clear();
    editor::visit_rectangle(stamp, 4, 2, -2, 0, 0, 5, [&](size_t cell,blit::TileRef tile) { cells[cell] = tile; });
    CHECK((cells == Cells{{0, 7}, {4, 7}})); // The pattern keeps its phase from the clipped corner.
  }

  void flood_fills_the_matching_four_connected_region() {
    // 0 0 1 0
    // 1 0 1 0
    // 0 0 1 0   (cell 8 matches but has a flip)
    const blit::TileRef tiles[] = {0, 0, 1, 0,
                                 1, 0, 1, 0,
                                 0, 0, 1, 0};
    uint8_t transforms[12] = {};
    transforms[8] = 1;
    std::vector<uint32_t> queue;
    std::vector<uint8_t> seen;
    Cells cells;
    const editor::TileStamp stamp{2, 1, {5, 6}};
    editor::visit_flood(tiles, transforms, 4, 3, 1, 0, stamp, queue, seen, [&](size_t cell,blit::TileRef tile) { cells[cell] = tile; });
    // Cells 3, 7 and 11 also hold 0 but are walled off by the column of 1s.
    CHECK((cells == Cells{{0, 6}, {1, 5}, {5, 5}, {9, 5}}));
    cells.clear();
    editor::visit_flood(tiles, nullptr, 4, 3, 1, 0, editor::TileStamp::single(9), queue, seen,
                        [&](size_t cell,blit::TileRef tile) { cells[cell] = tile; });
    CHECK(cells.size() == 5 && cells.count(8)); // Without transforms the flipped cell matches.
    cells.clear();
    editor::visit_flood(tiles, transforms, 4, 3, 4, 0, stamp, queue, seen, [&](size_t cell,blit::TileRef) { cells[cell] = 0; });
    CHECK(cells.empty());
  }

  sdk::TerrainSet corner_set(size_t colors) {
    sdk::TerrainSet set;
    set.name = "Ground";
    for(size_t i = 0; i < colors; ++i) set.colors.push_back({i ? "Dirt" : "Grass", "#000000", 0});
    return set;
  }

  void corner_coverage_counts_exact_combinations_and_lists_the_missing() {
    auto set = corner_set(2);
    auto coverage = editor::terrain_coverage(set, false);
    CHECK(coverage.counted && coverage.required == 16 && coverage.covered == 0 && coverage.missing.size() == 16);
    // Solid grass: every corner (odd Wang slots) is color 1.
    set.tiles.push_back({1, {0, 1, 0, 1, 0, 1, 0, 1}});
    set.tiles.push_back({2, {0, 2, 0, 2, 0, 2, 0, 2}});
    set.tiles.push_back({3, {0, 2, 0, 2, 0, 2, 0, 2}}); // A duplicate variant covers nothing new.
    coverage = editor::terrain_coverage(set, false);
    CHECK(coverage.required == 16 && coverage.covered == 2 && coverage.missing.size() == 14);
    for(const auto &missing : coverage.missing) {
      CHECK(missing[0] == 0 && missing[2] == 0 && missing[4] == 0 && missing[6] == 0); // Corner sets never use edge slots.
      CHECK(missing != set.tiles[0].colors && missing != set.tiles[1].colors);
    }
    CHECK(editor::terrain_coverage(set, false, 3).missing.size() == 3);

    // Against unpainted cells there are 3^4 - 1 combinations (all-empty is the blank cell).
    coverage = editor::terrain_coverage(set, true);
    CHECK(coverage.required == 80 && coverage.covered == 2);
  }

  void edge_and_mixed_coverage_count_every_paintable_combination() {
    auto set = corner_set(1);
    set.kind = sdk::TerrainKind::Edge;
    const auto edges = editor::terrain_coverage(set, true);
    CHECK(edges.counted && edges.required == 15);
    for(const auto &missing : edges.missing) CHECK(missing[1] == 0 && missing[3] == 0 && missing[5] == 0 && missing[7] == 0);
    // Mixed sets use all eight slots: one terrain against empty cells has 2^8 - 1 combinations,
    // including corners that differ from both neighboring edges.
    set.kind = sdk::TerrainKind::Mixed;
    set.tiles.push_back({1, {1, 1, 1, 1, 1, 1, 1, 1}});
    const auto mixed = editor::terrain_coverage(set, true);
    CHECK(mixed.counted && mixed.required == 255 && mixed.covered == 1);
    auto two = corner_set(2);
    two.kind = sdk::TerrainKind::Mixed;
    CHECK(editor::terrain_coverage(two, false).required == 256);
    CHECK(editor::terrain_coverage(two, true).required == 6560);
    two.colors.push_back({"Water", "#0000ff", 0});
    CHECK(!editor::terrain_coverage(two, true).counted); // 4^8 combinations exceed the listing limit.
    CHECK(!editor::terrain_coverage(corner_set(0), true).counted);
  }

  void zone_outlines_merge_same_colored_neighbors() {
    const auto top_left = editor::terrain_zone_shape(sdk::TerrainKind::Corner, 7);
    CHECK(top_left.count == 4 && top_left.points[0] == (std::array<float, 2>{0, 0}) && top_left.points[2] == (std::array<float, 2>{.5f, .5f}));
    CHECK((top_left.neighbor == std::array<int, 4>{-1, 1, 5, -1}));
    std::array<uint8_t, 8> colors{0, 1, 0, 1, 0, 1, 0, 1};
    CHECK(editor::terrain_zone_outlined(top_left, 0, colors, 7));  // Tile edge.
    CHECK(!editor::terrain_zone_outlined(top_left, 1, colors, 7)); // Same color to the right: one region.
    colors[1] = 2;
    CHECK(editor::terrain_zone_outlined(top_left, 1, colors, 7));
    CHECK(editor::terrain_zone_shape(sdk::TerrainKind::Corner, 0).count == 0); // Corner sets have no edge zones.

    const auto top = editor::terrain_zone_shape(sdk::TerrainKind::Edge, 0);
    CHECK(top.count == 3 && (top.neighbor == std::array<int, 4>{-1, 2, 6, -1}));
    const auto middle = editor::terrain_zone_shape(sdk::TerrainKind::Mixed, 0);
    CHECK(middle.count == 4 && (middle.neighbor == std::array<int, 4>{-1, 1, -1, 7})); // Bottom is the untagged center.
  }

  // One row of 6 px tiles: green, brown, green-left/brown-right, and transparent-top/green-bottom.
  std::vector<uint8_t> detection_atlas() {
    constexpr int size = 6, width = 4 * size;
    std::vector<uint8_t> rgba(size_t(width) * size * 4, 0);
    const auto put = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b) {
      auto *p = &rgba[(size_t(y) * width + x) * 4];
      p[0] = r; p[1] = g; p[2] = b; p[3] = 255;
    };
    for(int y = 0; y < size; ++y)
      for(int x = 0; x < size; ++x) {
        put(x, y, 60, 170, 70);                                                    // Tile 1: grass.
        put(size + x, y, 150, 100, 50);                                            // Tile 2: dirt.
        if(x < size / 2) put(2 * size + x, y, 70, 160, 60); else put(2 * size + x, y, 140, 95, 55); // Tile 3.
        if(y >= size / 2) put(3 * size + x, y, 55, 175, 75);                       // Tile 4.
      }
    return rgba;
  }

  void detection_tags_slots_by_nearest_representative_color() {
    auto set = corner_set(2);
    set.colors[0].cell = 1;
    set.colors[1].cell = 2;
    const auto atlas = detection_atlas();
    const auto found = editor::detect_terrain_tags(atlas.data(), 24, 6, 6, set, {3, 4, 9});
    CHECK(found.error.empty() && found.tiles.size() == 2); // Cell 9 is outside the atlas.
    CHECK(found.tiles[0].cell == 3 && (found.tiles[0].colors == std::array<uint8_t, 8>{0, 2, 0, 2, 0, 1, 0, 1}));
    CHECK(found.tiles[1].cell == 4 && (found.tiles[1].colors == std::array<uint8_t, 8>{0, 0, 0, 1, 0, 1, 0, 0}));

    auto edges = set;
    edges.kind = sdk::TerrainKind::Edge;
    const auto edge_found = editor::detect_terrain_tags(atlas.data(), 24, 6, 6, edges, {3});
    CHECK(edge_found.tiles.size() == 1 && edge_found.tiles[0].colors[2] == 2 && edge_found.tiles[0].colors[6] == 1);

    set.colors[1].cell = 0;
    const auto missing = editor::detect_terrain_tags(atlas.data(), 24, 6, 6, set, {3});
    CHECK(missing.tiles.empty() && missing.error.find("Dirt") != std::string::npos);
    set.colors[1].cell = 4;
    CHECK(editor::detect_terrain_tags(atlas.data(), 24, 6, 6, set, {3}).error.empty()); // Partly opaque representative is usable.
  }

  void tag_descriptions_name_colors_clockwise_from_top_left() {
    const auto set = corner_set(2);
    CHECK(editor::describe_terrain_tags(set, {0, 1, 0, 2, 0, 0, 0, 2}) ==
          "top-left Dirt, top-right Grass, bottom-right Dirt, bottom-left No terrain");
    auto edges = set;
    edges.kind = sdk::TerrainKind::Edge;
    CHECK(editor::describe_terrain_tags(edges, {1, 0, 2, 0, 0, 0, 9, 0}) == "top Grass, right Dirt, bottom No terrain, left No terrain");
  }

  void terrain_colors_parse_only_full_hex_triplets() {
    CHECK(editor::terrain_rgb("#5CE65c", 7) == 0x5ce65c);
    CHECK(editor::terrain_rgb("#5ce65", 7) == 7);
    CHECK(editor::terrain_rgb("5ce65cc", 7) == 7);
    CHECK(editor::terrain_rgb("#5ce6zc", 7) == 7);
  }

  void new_terrains_get_the_first_unused_palette_color() {
    sdk::TerrainSet set;
    std::vector<std::string> given;
    for(size_t i = 0; i < editor::terrain_palette.size(); ++i) {
      given.push_back(editor::next_terrain_color(set));
      set.colors.push_back({"T" + std::to_string(i), given.back(), 0});
    }
    // Every terrain of a fresh set gets its own colour, in palette order.
    for(size_t i = 0; i < given.size(); ++i) CHECK(given[i] == editor::terrain_palette[i]);
    // A palette colour already used, in any case, is skipped; custom colours block nothing.
    sdk::TerrainSet edited;
    edited.colors.push_back({"Grass", "#5CE65C", 0});
    edited.colors.push_back({"Dirt", "#123456", 0});
    CHECK(editor::next_terrain_color(edited) == editor::terrain_palette[1]);
    // With the palette used up, consecutive additions still differ.
    const auto ninth = editor::next_terrain_color(set);
    set.colors.push_back({"T8", ninth, 0});
    CHECK(ninth != editor::next_terrain_color(set));
  }
}

int main() {
  atlas_rectangles_become_stamps_in_any_drag_direction();
  map_rectangles_copy_tiles_clipped_to_the_map();
  dabs_place_the_stamp_top_left_on_the_anchor_and_clip();
  pencil_strokes_repeat_on_a_grid_from_the_first_cell();
  rectangles_repeat_the_stamp_from_their_top_left();
  flood_fills_the_matching_four_connected_region();
  corner_coverage_counts_exact_combinations_and_lists_the_missing();
  edge_and_mixed_coverage_count_every_paintable_combination();
  zone_outlines_merge_same_colored_neighbors();
  detection_tags_slots_by_nearest_representative_color();
  tag_descriptions_name_colors_clockwise_from_top_left();
  terrain_colors_parse_only_full_hex_triplets();
  new_terrains_get_the_first_unused_palette_color();
  std::puts("Tile tool tests passed");
}
