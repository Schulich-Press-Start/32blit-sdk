#include <gtest/gtest.h>
#include "terrain_tiles.hpp"
#include "tileset_descriptor.hpp"

namespace {
  using Signature = std::array<uint8_t, 8>;
  using MapCells = std::array<blit::TileRef, 9>;
  using Changes = std::array<sdk::TerrainPaintChange, 9>;
  using Json = nlohmann::json;

  sdk::TerrainSet complete_set(sdk::TerrainKind kind) {
    sdk::TerrainSet set{"Ground", kind, {{"Dirt", "#aa6633", 1}}, {}};
    const unsigned combinations = kind == sdk::TerrainKind::Mixed ? 256 : 16;
    for(unsigned mask = 1; mask < combinations; ++mask) {
      sdk::TerrainTile tile{static_cast<uint8_t>(mask), {}};
      unsigned bit = 0;
      for(unsigned slot = 0; slot < 8; ++slot) {
        if(!sdk::terrain_slot_active(kind, slot)) continue;
        tile.colors[slot] = static_cast<uint8_t>((mask >> bit++) & 1u);
      }
      set.tiles.push_back(tile);
    }
    return set;
  }

  Signature signature(const sdk::TerrainSet &set, blit::TileRef cell) {
    if(!cell) return {};
    for(const auto &tile : set.tiles)
      if(tile.cell == cell) return tile.colors;
    ADD_FAILURE() << "Unknown fixture tile " << unsigned(cell);
    return {};
  }

  void commit(MapCells &map, const Changes &changes, size_t count) {
    for(size_t index = 0; index < count; ++index) {
      ASSERT_LT(changes[index].cell, map.size());
      EXPECT_EQ(changes[index].transform, 0);
      map[changes[index].cell] = changes[index].tile;
    }
  }

  void expect_compatible(const sdk::TerrainSet &set, const MapCells &map) {
    for(int y = 0; y < 3; ++y) {
      for(int x = 0; x < 3; ++x) {
        const auto here = signature(set, map[y * 3 + x]);
        if(x < 2) {
          const auto right = signature(set, map[y * 3 + x + 1]);
          EXPECT_EQ(here[2], right[6]);
          EXPECT_EQ(here[1], right[7]);
          EXPECT_EQ(here[3], right[5]);
        }
        if(y < 2) {
          const auto below = signature(set, map[(y + 1) * 3 + x]);
          EXPECT_EQ(here[4], below[0]);
          EXPECT_EQ(here[3], below[1]);
          EXPECT_EQ(here[5], below[7]);
        }
      }
    }
  }

  Json descriptor_json() {
    return {
      {"image", "original.png"}, {"extension", {{"keep", true}}},
      {"terrains", Json::array({
        {{"name", "Corners"}, {"kind", "corner"}, {"cell", 2}, {"extension", "set"},
         {"colors", Json::array({{{"name", "Grass"}, {"color", "#12abCD"}, {"cell", 1}, {"extension", "color"}}})},
         {"tiles", Json::array({{{"cell", 2}, {"colors", {0, 1, 0, 1, 0, 0, 0, 0}}, {"extension", "tile"}}})}},
        {{"name", "Edges"}, {"kind", "edge"},
         {"colors", Json::array({{{"name", "Road"}, {"color", "#765432"}, {"cell", 0}}})},
         {"tiles", Json::array({{{"cell", 3}, {"colors", {1, 0, 1, 0, 0, 0, 0, 0}}}})}},
        {{"name", "Mixed"}, {"kind", "mixed"},
         {"colors", Json::array({{{"name", "Water"}, {"color", "#123456"}, {"cell", 255}}})},
         {"tiles", Json::array({{{"cell", 255}, {"colors", {1, 1, 0, 0, 0, 0, 1, 1}}}})}}
      })}
    };
  }

  void expect_rejected(const Json &json) {
    sdk::TilesetDescriptor output;
    output.image = "live.png";
    output.tile_size = 16;
    output.properties["Solid"].set(2);
    output.terrains.push_back(complete_set(sdk::TerrainKind::Edge));
    ASSERT_NE(sdk::read_tileset_descriptor(json, output), nullptr) << json.dump();
    EXPECT_EQ(output.image, "live.png");
    EXPECT_EQ(output.tile_size, 16);
    EXPECT_TRUE(output.properties.at("Solid")[2]);
    ASSERT_EQ(output.terrains.size(), 1u);
    EXPECT_EQ(output.terrains[0].kind, sdk::TerrainKind::Edge);
    EXPECT_EQ(output.terrains[0].tiles.size(), 15u);
  }
}

TEST(TerrainPaint, CornersShareAllFourVerticesAcrossNineCells) {
  const auto set = complete_set(sdk::TerrainKind::Corner);
  MapCells map{};
  Changes changes{};
  size_t count = 99;
  const char *error = "old error";
  ASSERT_TRUE(sdk::plan_terrain_paint(set, map.data(), nullptr, 3, 3, 1, 1, 1, changes, count, error));
  EXPECT_EQ(error, nullptr);
  EXPECT_EQ(count, 9u);
  // Planning is not committing.
  EXPECT_EQ(map, MapCells{});
  commit(map, changes, count);
  EXPECT_EQ(map, (MapCells{2, 6, 4, 3, 15, 12, 1, 9, 8}));
  expect_compatible(set, map);
}

TEST(TerrainPaint, EdgesChangeOnlyOppositeCardinalEdges) {
  const auto set = complete_set(sdk::TerrainKind::Edge);
  MapCells map{};
  Changes changes{};
  size_t count = 0;
  const char *error = nullptr;
  ASSERT_TRUE(sdk::plan_terrain_paint(set, map.data(), nullptr, 3, 3, 1, 1, 1, changes, count, error));
  EXPECT_EQ(count, 5u);
  commit(map, changes, count);
  EXPECT_EQ(map, (MapCells{0, 4, 0, 2, 15, 8, 0, 1, 0}));
  expect_compatible(set, map);
}

TEST(TerrainPaint, MixedCombinesSharedEdgesAndVertices) {
  const auto set = complete_set(sdk::TerrainKind::Mixed);
  MapCells map{};
  Changes changes{};
  size_t count = 0;
  const char *error = nullptr;
  ASSERT_TRUE(sdk::plan_terrain_paint(set, map.data(), nullptr, 3, 3, 1, 1, 1, changes, count, error));
  EXPECT_EQ(count, 9u);
  commit(map, changes, count);
  EXPECT_EQ(map, (MapCells{8, 56, 32, 14, 255, 224, 2, 131, 128}));
  expect_compatible(set, map);
}

TEST(TerrainPaint, BoundariesClipFootprintAndEraseReturnsToEmpty) {
  for(const auto kind : {sdk::TerrainKind::Corner, sdk::TerrainKind::Edge, sdk::TerrainKind::Mixed}) {
    SCOPED_TRACE(sdk::terrain_kind_name(kind));
    const auto set = complete_set(kind);
    Changes changes{};
    const char *error = nullptr;
    size_t count = 0;
    for(const auto origin : {0, 2, 6, 8}) {
      MapCells map{};
      ASSERT_TRUE(sdk::plan_terrain_paint(set, map.data(), nullptr, 3, 3, origin % 3, origin / 3, 1, changes, count, error));
      EXPECT_EQ(count, kind == sdk::TerrainKind::Edge ? 3u : 4u);
      commit(map, changes, count);
      expect_compatible(set, map);
      ASSERT_TRUE(sdk::plan_terrain_paint(set, map.data(), nullptr, 3, 3, origin % 3, origin / 3, 0, changes, count, error));
      commit(map, changes, count);
      EXPECT_EQ(map, MapCells{});
    }
    blit::TileRef single = 0;
    ASSERT_TRUE(sdk::plan_terrain_paint(set, &single, nullptr, 1, 1, 0, 0, 1, changes, count, error));
    ASSERT_EQ(count, 1u);
    EXPECT_EQ(changes[0].cell, 0u);
    EXPECT_EQ(changes[0].tile, kind == sdk::TerrainKind::Mixed ? 255 : 15);
  }
}

TEST(TerrainPaint, PreservesUnpaintedColorsAndDoesNotPropagateBeyondTheDab) {
  auto set = complete_set(sdk::TerrainKind::Corner);
  set.colors.push_back({"Stone", "#999999", 200});
  const Signature stone{0, 2, 0, 2, 0, 2, 0, 2};
  set.tiles.push_back({200, stone});
  constexpr unsigned painted[9] = {2, 6, 4, 3, 15, 12, 1, 9, 8};
  for(unsigned index = 0; index < 9; ++index) {
    auto slots = stone;
    for(unsigned corner = 0; corner < 4; ++corner)
      if(painted[index] & (1u << corner)) slots[corner * 2 + 1] = 1;
    // The center's full signature already exists as cell 15.
    if(index != 4) set.tiles.push_back({static_cast<uint8_t>(100 + index), slots});
  }
  std::array<blit::TileRef, 25> map;
  map.fill(200);
  Changes changes{};
  size_t count = 0;
  const char *error = nullptr;
  ASSERT_TRUE(sdk::plan_terrain_paint(set, map.data(), nullptr, 5, 5, 2, 2, 1, changes, count, error));
  ASSERT_EQ(count, 9u);
  for(size_t index = 0; index < count; ++index) map[changes[index].cell] = changes[index].tile;
  for(int y = 0; y < 5; ++y) {
    for(int x = 0; x < 5; ++x) {
      if(x == 0 || y == 0 || x == 4 || y == 4) EXPECT_EQ(map[y * 5 + x], 200);
      else EXPECT_EQ(map[y * 5 + x], x == 2 && y == 2 ? 15 : 100 + (y - 1) * 3 + x - 1);
    }
  }
}

TEST(TerrainPaint, DuplicateSignaturesChooseLowestIdButRetainExistingVariant) {
  sdk::TerrainSet set{"Ground", sdk::TerrainKind::Corner, {{"Dirt", "#aa6633", 1}}, {
    {9, {0, 1, 0, 1, 0, 1, 0, 1}}, {3, {0, 1, 0, 1, 0, 1, 0, 1}}, {20, {}}
  }};
  blit::TileRef map = 0;
  Changes changes{};
  size_t count = 0;
  const char *error = nullptr;
  ASSERT_TRUE(sdk::plan_terrain_paint(set, &map, nullptr, 1, 1, 0, 0, 1, changes, count, error));
  ASSERT_EQ(count, 1u);
  EXPECT_EQ(changes[0].tile, 3);
  map = 9;
  ASSERT_TRUE(sdk::plan_terrain_paint(set, &map, nullptr, 1, 1, 0, 0, 1, changes, count, error));
  EXPECT_EQ(count, 0u);
  EXPECT_EQ(map, 9);
  ASSERT_TRUE(sdk::plan_terrain_paint(set, &map, nullptr, 1, 1, 0, 0, 0, changes, count, error));
  ASSERT_EQ(count, 1u);
  // Empty is the lowest all-zero candidate.
  EXPECT_EQ(changes[0].tile, 0);
  map = 20;
  ASSERT_TRUE(sdk::plan_terrain_paint(set, &map, nullptr, 1, 1, 0, 0, 0, changes, count, error));
  // Existing all-zero art is a valid retained variant.
  EXPECT_EQ(count, 0u);
}

TEST(TerrainPaint, MissingLateTransitionDoesNotPublishPartialChanges) {
  auto set = complete_set(sdk::TerrainKind::Corner);
  for(auto tile = set.tiles.begin(); tile != set.tiles.end(); ++tile) {
    if(tile->cell == 8) { set.tiles.erase(tile); break; }
  }
  const MapCells map{};
  Changes changes{};
  for(auto &change : changes) change = {999, 77, 66};
  size_t count = 99;
  const char *error = nullptr;
  sdk::TerrainPaintIssue issue;
  EXPECT_FALSE(sdk::plan_terrain_paint(set, map.data(), nullptr, 3, 3, 1, 1, 1, changes, count, error, &issue));
  EXPECT_EQ(count, 0u);
  ASSERT_NE(error, nullptr);
  EXPECT_NE(std::string(error).find("transition"), std::string::npos);
  EXPECT_EQ(issue.cell, 8u);
  EXPECT_EQ(issue.colors, (Signature{0, 0, 0, 0, 0, 0, 0, 1}));
  EXPECT_EQ(map, MapCells{});
  for(const auto &change : changes) {
    EXPECT_EQ(change.cell, 999u);
    EXPECT_EQ(change.tile, 77);
    EXPECT_EQ(change.transform, 66);
  }
}

TEST(TerrainPaint, RefusesUnassignedOrTransformedAffectedArtWithoutMutation) {
  const auto set = complete_set(sdk::TerrainKind::Corner);
  MapCells map{};
  Changes changes{};
  size_t count = 0;
  const char *error = nullptr;
  map[8] = 222;
  EXPECT_FALSE(sdk::plan_terrain_paint(set, map.data(), nullptr, 3, 3, 1, 1, 1, changes, count, error));
  EXPECT_EQ(count, 0u);
  EXPECT_EQ(map[8], 222);
  ASSERT_NE(error, nullptr);
  EXPECT_NE(std::string(error).find("Assign"), std::string::npos);
  map[8] = 8;
  for(const uint8_t transform : {uint8_t{1}, uint8_t{2}, uint8_t{4}, uint8_t{7}, uint8_t{255}}) {
    std::array<uint8_t, 9> transforms{};
    transforms[8] = transform;
    EXPECT_FALSE(sdk::plan_terrain_paint(set, map.data(), transforms.data(), 3, 3, 1, 1, 1, changes, count, error));
    EXPECT_EQ(count, 0u);
    EXPECT_EQ(map[8], 8);
    EXPECT_EQ(transforms[8], transform);
    ASSERT_NE(error, nullptr);
    EXPECT_NE(std::string(error).find("transformed"), std::string::npos);
  }
  // Diagonals are outside an edge-only dab, so unrelated art is untouched.
  const auto edge = complete_set(sdk::TerrainKind::Edge);
  map[8] = 222;
  ASSERT_TRUE(sdk::plan_terrain_paint(edge, map.data(), nullptr, 3, 3, 1, 1, 1, changes, count, error));
  commit(map, changes, count);
  EXPECT_EQ(map[8], 222);
}

TEST(TerrainPaint, RejectsInvalidCoordinatesAndColorAndHandlesEmptyNoop) {
  const auto set = complete_set(sdk::TerrainKind::Corner);
  blit::TileRef map = 0;
  Changes changes{};
  size_t count = 0;
  const char *error = nullptr;
  EXPECT_FALSE(sdk::plan_terrain_paint(set, nullptr, nullptr, 1, 1, 0, 0, 1, changes, count, error));
  EXPECT_FALSE(sdk::plan_terrain_paint(set, &map, nullptr, 0, 1, 0, 0, 1, changes, count, error));
  EXPECT_FALSE(sdk::plan_terrain_paint(set, &map, nullptr, 1, -1, 0, 0, 1, changes, count, error));
  EXPECT_FALSE(sdk::plan_terrain_paint(set, &map, nullptr, 1, 1, -1, 0, 1, changes, count, error));
  EXPECT_FALSE(sdk::plan_terrain_paint(set, &map, nullptr, 1, 1, 0, 1, 1, changes, count, error));
  EXPECT_FALSE(sdk::plan_terrain_paint(set, &map, nullptr, 1, 1, 0, 0, 2, changes, count, error));
  EXPECT_EQ(count, 0u);
  sdk::TerrainPaintIssue issue{999, {1, 1, 1, 1, 1, 1, 1, 1}};
  ASSERT_TRUE(sdk::plan_terrain_paint(set, &map, nullptr, 1, 1, 0, 0, 0, changes, count, error, &issue));
  EXPECT_EQ(count, 0u);
  EXPECT_EQ(error, nullptr);
  EXPECT_EQ(issue.cell, 0u);
  EXPECT_EQ(issue.colors, Signature{});
}

TEST(TerrainDescriptor, AllKindsRoundTripAndRetainUnknownFields) {
  auto json = descriptor_json();
  sdk::TilesetDescriptor descriptor;
  ASSERT_EQ(sdk::read_tileset_descriptor(json, descriptor), nullptr);
  ASSERT_EQ(descriptor.terrains.size(), 3u);
  EXPECT_EQ(descriptor.terrains[0].kind, sdk::TerrainKind::Corner);
  EXPECT_EQ(descriptor.terrains[1].kind, sdk::TerrainKind::Edge);
  EXPECT_EQ(descriptor.terrains[2].kind, sdk::TerrainKind::Mixed);
  EXPECT_EQ(descriptor.terrains[2].colors[0].cell, 255);
  EXPECT_EQ(descriptor.terrains[2].tiles[0].cell, 255);
  descriptor.terrains[0].colors[0].color = "#abcdef";
  sdk::write_tileset_descriptor(json, descriptor);
  EXPECT_EQ(json["extension"]["keep"], true);
  EXPECT_EQ(json["terrains"][0]["cell"], 2);
  EXPECT_EQ(json["terrains"][0]["extension"], "set");
  EXPECT_EQ(json["terrains"][0]["colors"][0]["extension"], "color");
  EXPECT_EQ(json["terrains"][0]["tiles"][0]["extension"], "tile");
  EXPECT_EQ(json["terrains"][0]["colors"][0]["color"], "#abcdef");
  sdk::TilesetDescriptor reread;
  ASSERT_EQ(sdk::read_tileset_descriptor(json, reread), nullptr);
  EXPECT_EQ(reread.terrains[0].tiles[0].colors, descriptor.terrains[0].tiles[0].colors);
  descriptor.terrains.erase(descriptor.terrains.begin() + 1);
  sdk::write_tileset_descriptor(json, descriptor);
  ASSERT_EQ(json["terrains"].size(), 2u);
  EXPECT_EQ(json["terrains"][1]["name"], "Mixed");
  descriptor.terrains.clear();
  sdk::write_tileset_descriptor(json, descriptor);
  EXPECT_FALSE(json.contains("terrains"));
}

TEST(TerrainDescriptor, MissingMetadataAndEmptyAuthoringSetsAreCompatible) {
  Json json = {{"image", "old.png"}, {"tiles", {{"1", {{"Solid", true}}}}}};
  sdk::TilesetDescriptor descriptor;
  descriptor.terrains.push_back(complete_set(sdk::TerrainKind::Corner));
  ASSERT_EQ(sdk::read_tileset_descriptor(json, descriptor), nullptr);
  EXPECT_TRUE(descriptor.terrains.empty());
  EXPECT_TRUE(descriptor.properties.at("Solid")[1]);
  sdk::write_tileset_descriptor(json, descriptor);
  EXPECT_FALSE(json.contains("terrains"));
  json["terrains"] = Json::array({{{"name", "New"}, {"kind", "mixed"}, {"colors", Json::array()}, {"tiles", Json::array()}}});
  ASSERT_EQ(sdk::read_tileset_descriptor(json, descriptor), nullptr);
  EXPECT_TRUE(descriptor.terrains[0].colors.empty());
  EXPECT_TRUE(descriptor.terrains[0].tiles.empty());
  json = descriptor_json();
  json["terrains"][0]["colors"][0].erase("cell");
  ASSERT_EQ(sdk::read_tileset_descriptor(json, descriptor), nullptr);
  EXPECT_EQ(descriptor.terrains[0].colors[0].cell, 0);
}

TEST(TerrainDescriptor, AcceptsMaximumColorIdsAndDuplicateSignatures) {
  Json colors = Json::array();
  for(unsigned id = 1; id <= 255; ++id)
    colors.push_back({{"name", "Color " + std::to_string(id)}, {"color", "#abcdef"}, {"cell", 255}});
  Json json = {{"image", "atlas.png"}, {"terrains", Json::array({
    {{"name", "All colors"}, {"kind", "mixed"}, {"colors", colors}, {"tiles", Json::array({
      {{"cell", 255}, {"colors", {255, 255, 255, 255, 255, 255, 255, 255}}},
      {{"cell", 1}, {"colors", {255, 255, 255, 255, 255, 255, 255, 255}}}
    })}}
  })}};
  sdk::TilesetDescriptor descriptor;
  ASSERT_EQ(sdk::read_tileset_descriptor(json, descriptor), nullptr);
  ASSERT_EQ(descriptor.terrains[0].colors.size(), 255u);
  blit::TileRef map = 0;
  Changes changes{};
  size_t count = 0;
  const char *error = nullptr;
  ASSERT_TRUE(sdk::plan_terrain_paint(descriptor.terrains[0], &map, nullptr, 1, 1, 0, 0, 255, changes, count, error));
  ASSERT_EQ(count, 1u);
  EXPECT_EQ(changes[0].tile, 1);
  sdk::write_tileset_descriptor(json, descriptor);
  ASSERT_EQ(sdk::read_tileset_descriptor(json, descriptor), nullptr);
  EXPECT_EQ(descriptor.terrains[0].tiles[0].colors[7], 255);
}

TEST(TerrainDescriptor, RejectsInvalidMetadataTransactionally) {
  auto json = descriptor_json();
  json["terrains"] = Json::object();
  expect_rejected(json);
  json = descriptor_json();
  json["terrains"].push_back(json["terrains"][0]);
  expect_rejected(json);
  for(const Json invalid : {Json{}, Json(3), Json(""), Json(std::string("bad\0name", 8))}) {
    json = descriptor_json(); json["terrains"][0]["name"] = invalid; expect_rejected(json);
    json = descriptor_json(); json["terrains"][0]["colors"][0]["name"] = invalid; expect_rejected(json);
  }
  for(const Json invalid : {Json{}, Json(0), Json("roads")}) {
    json = descriptor_json(); json["terrains"][0]["kind"] = invalid; expect_rejected(json);
  }
  json = descriptor_json(); json["terrains"][0]["colors"].push_back(json["terrains"][0]["colors"][0]); expect_rejected(json);
  json = descriptor_json(); json["terrains"][0]["tiles"].push_back(json["terrains"][0]["tiles"][0]); expect_rejected(json);
  for(const Json invalid : {Json{}, Json(3), Json("123456"), Json("#xyzxyz"), Json("#12345678")}) {
    json = descriptor_json(); json["terrains"][0]["colors"][0]["color"] = invalid; expect_rejected(json);
  }
  for(const Json invalid : {Json{}, Json(-1), Json(uint64_t(UINT32_MAX) + 1), Json(1.5), Json("1"), Json(uint64_t(-1))}) {
    json = descriptor_json(); json["terrains"][0]["colors"][0]["cell"] = invalid; expect_rejected(json);
    json = descriptor_json(); json["terrains"][0]["tiles"][0]["cell"] = invalid; expect_rejected(json);
  }
  json = descriptor_json(); json["terrains"][0]["tiles"][0]["cell"] = 0; expect_rejected(json);
  for(const Json invalid : {Json{}, Json(-1), Json(2), Json(256), Json(1.5), Json("1")}) {
    json = descriptor_json(); json["terrains"][0]["tiles"][0]["colors"][1] = invalid; expect_rejected(json);
  }
  for(const auto key : {"colors", "tiles"}) {
    json = descriptor_json(); json["terrains"][0][key] = Json::object(); expect_rejected(json);
    json = descriptor_json(); json["terrains"][0][key] = Json::array();
    for(int index = 0; index < 256; ++index) json["terrains"][0][key].push_back(Json::object());
    expect_rejected(json);
    json = descriptor_json(); json["terrains"][0][key][0] = 2; expect_rejected(json);
  }
  for(const auto slots : {7, 9}) {
    json = descriptor_json(); json["terrains"][0]["tiles"][0]["colors"] = std::vector<int>(slots, 0); expect_rejected(json);
  }
  json = descriptor_json(); json["terrains"][0]["tiles"][0]["colors"][0] = 1; expect_rejected(json);
  json = descriptor_json(); json["terrains"][1]["tiles"][0]["colors"][1] = 1; expect_rejected(json);
  for(const auto key : {"name", "kind", "colors", "tiles"}) {
    json = descriptor_json(); json["terrains"][0].erase(key); expect_rejected(json);
  }
}

TEST(TerrainDescriptor, AtlasFitIncludesAssignedAndRepresentativeArt) {
  auto set = complete_set(sdk::TerrainKind::Edge);
  std::vector<sdk::TerrainSet> sets{set};
  EXPECT_TRUE(sdk::terrain_tiles_fit_atlas(sets, 15));
  EXPECT_FALSE(sdk::terrain_tiles_fit_atlas(sets, 14));
  sets[0].colors[0].cell = 16;
  EXPECT_FALSE(sdk::terrain_tiles_fit_atlas(sets, 15));
  EXPECT_TRUE(sdk::terrain_tiles_fit_atlas(sets, 16));
  sets[0].colors[0].cell = 0;
  sets[0].tiles.clear();
  EXPECT_TRUE(sdk::terrain_tiles_fit_atlas(sets, 0));
}
