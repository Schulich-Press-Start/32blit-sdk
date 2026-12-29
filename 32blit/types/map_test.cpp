#include <gtest/gtest.h>
#include "map.hpp"
#include "tile_geometry.hpp"
#include "../../libs/tests/support/api_stub.hpp"

// map.cpp reads files through the engine, which refers to the port API table.
namespace { const blit::APIConst map_api{}; }
BLIT_TEST_API(map_api)

namespace {
  constexpr uint8_t legacy[] = {
    'B', 'T', 'M', 'P', 1, 0, 2, 0, 1, 0, 2, 0,
    1, 'z', 1, 2, 0, 7,
    1, 'a', 3, 4, 2, 5,
  };
  const std::vector<uint8_t> version_two{
    'B', 'T', 'M', 'P', 2, 0, 2, 0, 1, 0, 2, 0,
    1, 'z', 0, 0, 0, 0x80, 1, 2, 0, 7,
    1, 'a', 0xff, 0xff, 0xff, 0x7f, 3, 4, 2, 5,
  };
}

TEST(NativeMap, ReadsLegacyLayersInDocumentOrder) {
  const auto map = blit::load_tiled_map(legacy, sizeof(legacy));
  ASSERT_TRUE(map);
  EXPECT_EQ(map->layer_order, (std::vector<std::string>{"z", "a"}));
  EXPECT_EQ(map->layers.at("z").layer, 2);
  EXPECT_EQ(map->layers.at("a").layer, 1);
  EXPECT_EQ(map->layers.at("z").tiles, (std::vector<blit::TileRef>{1, 2}));
  EXPECT_EQ(map->layers.at("a").transforms, (std::vector<uint8_t>{2, 5}));
}

TEST(NativeMap, PreservesLegacySignedOrdersWhenWritingNativeVersionThree) {
  const auto map = blit::load_tiled_map(legacy, sizeof(legacy));
  ASSERT_TRUE(map);
  map->layers.at("z").layer = INT32_MIN;
  map->layers.at("a").layer = INT32_MAX;

  const auto native = blit::write_map(*map);
  const auto reopened = blit::load_tiled_map(native.data(), native.size());
  ASSERT_TRUE(reopened);
  EXPECT_EQ(reopened->layer_order, map->layer_order);
  EXPECT_EQ(reopened->layers.at("z").layer, INT32_MIN);
  EXPECT_EQ(reopened->layers.at("a").layer, INT32_MAX);
  EXPECT_EQ(blit::write_map(*reopened), native);
}

TEST(NativeMap, RejectsIncompleteOrUnsupportedAssets) {
  for(std::size_t size = 0; size < version_two.size(); ++size) {
    SCOPED_TRACE(size);
    EXPECT_FALSE(blit::load_tiled_map(version_two.data(), size));
  }
  auto invalid = version_two;
  invalid.push_back(0);
  EXPECT_FALSE(blit::load_tiled_map(invalid.data(), invalid.size()));
  invalid.pop_back();
  invalid[4] = 4;
  EXPECT_FALSE(blit::load_tiled_map(invalid.data(), invalid.size()));
}

TEST(NativeMap, AddLayerAcceptsEightBitTilesLikeUpstreamExamples) {
  blit::Map map(blit::Rect(0, 0, 2, 1));
  const std::vector<uint8_t> tiles{3, 255};
  map.add_layer("ground", tiles);
  const auto &layer = map.layers.at("ground");
  EXPECT_EQ(layer.tiles, (std::vector<blit::TileRef>{3, 255}));
  EXPECT_EQ(layer.transforms.size(), 2u);
  EXPECT_EQ(layer.tile_at(blit::Point(1, 0)), 255u);
  EXPECT_EQ(map.layer_order, (std::vector<std::string>{"ground"}));
}

TEST(NativeMap, AddLayerAcceptsBracedTileLists) {
  blit::Map map(blit::Rect(0, 0, 2, 1));
  map.add_layer("braced", {1, 2});
  EXPECT_EQ(map.layers.at("braced").tiles, (std::vector<blit::TileRef>{1, 2}));
}

TEST(TileGeometry, CountsWholeCellsInAnyNumberOfColumns) {
  EXPECT_EQ(blit::atlas_tile_count(45, 30, 15), 6);
  EXPECT_EQ(blit::atlas_tile_count(255, 1, 1), 255);
  EXPECT_EQ(blit::atlas_tile_count(128, 128, blit::default_tile_size), 256);
  EXPECT_EQ(blit::atlas_tile_count(257, 1, 1), 257);
  EXPECT_EQ(blit::atlas_tile_count(46, 30, 15), 0);
  EXPECT_EQ(blit::atlas_tile_count(45, 31, 15), 0);
  EXPECT_EQ(blit::atlas_tile_count(45, 30, 0), 0);
  EXPECT_EQ(blit::atlas_tile_count(0, 30, 15), 0);
}
