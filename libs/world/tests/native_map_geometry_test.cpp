#include <gtest/gtest.h>
#include "../../../32blit/types/map.hpp"
#include "tileset_descriptor.hpp"
#include "tile_props.hpp"
#include "tile_movement.hpp"
#include "grid_step.hpp"
#include "grid_route.hpp"

namespace {
  using Kind = blit::MapProjectionKind;
  using Axis = blit::MapStaggerAxis;
  using Index = blit::MapStaggerIndex;
  using Json = nlohmann::json;

  template<class Bounds> bool contains(Bounds rect, blit::Point p) {
    return p.x >= rect.x && p.y >= rect.y && int64_t(p.x) < int64_t(rect.x) + rect.w &&
           int64_t(p.y) < int64_t(rect.y) + rect.h;
  }
  void put_word(std::vector<uint8_t> &out, uint32_t word) {
    for(unsigned shift = 0; shift < 32; shift += 8) out.push_back(uint8_t(word >> shift));
  }
}

TEST(NativeMapProjection, PicksCentersAndBothSidesOfEveryEdgeInEveryProjection) {
  for(const auto kind : {Kind::Orthogonal, Kind::Isometric, Kind::Staggered, Kind::Hexagonal, Kind::Oblique})
    for(const auto axis : {Axis::X, Axis::Y}) for(const auto index : {Index::Even, Index::Odd}) {
      blit::MapProjection p;
      p.kind = kind; p.cell_width = 32; p.cell_height = 18; p.hex_side_length = 8;
      p.stagger_axis = axis; p.stagger_index = index; p.origin = {53, -31}; p.skew_x = 7; p.skew_y = -3;
      ASSERT_TRUE(p.valid());
      for(int y = -3; y <= 3; ++y) for(int x = -3; x <= 3; ++x) {
        SCOPED_TRACE((testing::Message() << unsigned(kind) << ':' << unsigned(axis) << ':' << unsigned(index) << ':' << x << ',' << y));
        const blit::Point cell(x, y);
        const auto center = p.cell_center_precise(cell);
        EXPECT_EQ(p.pick(center.x, center.y), cell);
        const auto inverse = p.world_to_cell_precise(center.x, center.y);
        EXPECT_NEAR(inverse.x, x + 0.5, 1e-10); EXPECT_NEAR(inverse.y, y + 0.5, 1e-10);
        const auto forward = p.cell_to_world_precise(inverse.x, inverse.y);
        EXPECT_NEAR(forward.x, center.x, 1e-10); EXPECT_NEAR(forward.y, center.y, 1e-10);
        EXPECT_TRUE(contains(p.visible_cells({std::floor(center.x), std::floor(center.y), 1, 1}), cell));
        std::array<blit::MapProjectionPoint, 6> vertices;
        const auto count = p.cell_polygon(cell, vertices);
        for(unsigned i = 0; i < count; ++i) {
          const auto &a = vertices[i], &b = vertices[(i + 1) % count];
          if(a.x == b.x && a.y == b.y) continue;
          const double mx = (a.x + b.x) * 0.5, my = (a.y + b.y) * 0.5;
          constexpr double epsilon = 1e-5;
          EXPECT_EQ(p.pick(mx + (center.x - mx) * epsilon, my + (center.y - my) * epsilon), cell);
          EXPECT_NE(p.pick(mx - (center.x - mx) * epsilon, my - (center.y - my) * epsilon), cell);
          const auto owner = p.pick(mx, my);
          EXPECT_EQ(p.pick(mx, my), owner);
        }
      }
    }
}

TEST(NativeMapProjection, RetainsHalfOpenOrthogonalAndDiamondBoundarySemantics) {
  blit::Map map({-10, -10, 20, 20});
  ASSERT_TRUE(map.set_cell_size({30, 14}));
  map.projection.origin = {11, -7};
  EXPECT_EQ(map.cell_at({10, -8}), blit::Point(-1, -1));
  EXPECT_EQ(map.cell_at({41, 7}), blit::Point(1, 1));
  EXPECT_EQ(map.cell_rect({-1, 2}), blit::Rect(-19, 21, 30, 14));
  map.projection.kind = Kind::Isometric; map.projection.origin = {64, 0};
  EXPECT_EQ(map.cell_at({78, 7}), blit::Point(0, 0));
  EXPECT_EQ(map.cell_at({79, 7}), blit::Point(1, 0));
  EXPECT_EQ(map.cell_at({79, 6}), blit::Point(0, -1));
  map.projection.kind = Kind::Orthogonal; map.projection.origin = {};
  ASSERT_TRUE(map.set_cell_size({1, 1}));
  EXPECT_EQ(map.cell_at({-100000001, 100000003}), blit::Point(-100000001, 100000003));
  EXPECT_EQ(map.cell_rect({-100000001, 100000003}), blit::Rect(-100000001, 100000003, 1, 1));
}

TEST(NativeMapProjection, CullsOffsetArtConservativelyAndOrdersSparseDiamondsByDepth) {
  blit::Map map({0, 0, 0, 0}); map.infinite = true; map.projection.kind = Kind::Isometric;
  ASSERT_TRUE(map.set_cell_size({32, 18}));
  map.add_layer("tiles", {});
  auto &layer = map.layers.at("tiles");
  layer.chunks.push_back({{2, -2, 1, 1}, {70000}, {0}});
  layer.chunks.push_back({{-3, 0, 1, 1}, {90000}, {0}});
  layer.prepare_draw_order();
  std::vector<blit::TileRef> drawn;
  layer.for_each_visible_tile({-200, -200, 400, 400}, {}, [&](blit::Point, blit::TileRef ref, uint8_t, blit::Rect) { drawn.push_back(ref); });
  EXPECT_EQ(drawn, (std::vector<blit::TileRef>{90000, 70000}));
  const auto art = blit::map_tile_rect(map.projection, {2, -2}, {80, 60}, {200, -90});
  bool found = false;
  layer.for_each_visible_tile(art, {300, 180}, [&](blit::Point cell, blit::TileRef, uint8_t, blit::Rect) { found |= cell == blit::Point(2, -2); });
  EXPECT_TRUE(found);
}

TEST(NativeMapArt, PreservesRectangularTransformsHexRotationAndFractionalZoom) {
  const blit::Vec2 expected[8][4] = {
    {blit::Vec2(0,0),blit::Vec2(30,0),blit::Vec2(30,14),blit::Vec2(0,14)},
    {blit::Vec2(8,-8),blit::Vec2(8,22),blit::Vec2(22,22),blit::Vec2(22,-8)},
    {blit::Vec2(0,14),blit::Vec2(30,14),blit::Vec2(30,0),blit::Vec2(0,0)},
    {blit::Vec2(8,22),blit::Vec2(8,-8),blit::Vec2(22,-8),blit::Vec2(22,22)},
    {blit::Vec2(30,0),blit::Vec2(0,0),blit::Vec2(0,14),blit::Vec2(30,14)},
    {blit::Vec2(22,-8),blit::Vec2(22,22),blit::Vec2(8,22),blit::Vec2(8,-8)},
    {blit::Vec2(30,14),blit::Vec2(0,14),blit::Vec2(0,0),blit::Vec2(30,0)},
    {blit::Vec2(22,22),blit::Vec2(22,-8),blit::Vec2(8,-8),blit::Vec2(8,22)}
  };
  for(uint8_t bits = 0; bits < 8; ++bits) {
    const auto corners = blit::map_art_quad(blit::Vec2(), blit::Vec2(), {30,14}, bits, false);
    for(unsigned i = 0; i < 4; ++i) {
      EXPECT_FLOAT_EQ(corners[i].x, expected[bits][i].x); EXPECT_FLOAT_EQ(corners[i].y, expected[bits][i].y);
    }
  }
  const auto hex = blit::map_art_quad(blit::Vec2(), blit::Vec2(), {30,14}, 1, true);
  EXPECT_NEAR(hex[0].x, 7.5 + 7 * std::sqrt(3.0) * 0.5, 1e-5);
  EXPECT_NEAR(hex[0].y, 3.5 - 15 * std::sqrt(3.0) * 0.5, 1e-5);
  const auto rotated = blit::map_art_quad(blit::Vec2(10,20), blit::Vec2(0,14), {30,14}, 0, false, 90, 0.01f);
  EXPECT_NEAR(rotated[0].x, 10.14, 1e-5); EXPECT_NEAR(rotated[0].y, 20, 1e-5);
  EXPECT_NEAR(rotated[2].x, 10, 1e-5); EXPECT_NEAR(rotated[2].y, 20.3, 1e-5);
}

TEST(NativeMapCodec, RoundTripsSparseNegativeChunksMetadataAndFullWidthReferences) {
  blit::Map map({-100000, -100000, 200000, 200000}); map.infinite = true;
  map.projection.kind = Kind::Hexagonal; map.projection.cell_width = 30; map.projection.cell_height = 18;
  map.projection.hex_side_length = 8; map.metadata = R"({"properties":[{"type":"list","value":[1,2]}]})";
  map.tilesets = {{1, 1000, "tiles/a.tileset.json", "{}"}, {UINT32_MAX, 1, "tiles/b.tileset.json", "{}"}};
  map.add_layer("group", {}); map.layers.at("group").kind = blit::MapLayerKind::Group;
  map.add_layer("tiles", {});
  auto &layer = map.layers.at("tiles"); layer.parent = 0; layer.opacity = 0.25f; layer.blend_mode = "screen";
  layer.offset = blit::Vec2(-3.5f, 4.25f); layer.parallax = blit::Vec2(0.5f, 2); layer.tint = 0x12345678;
  layer.chunks.push_back({{-50000, -2, 2, 1}, {300, UINT32_MAX}, {15, 8}});
  const auto bytes = blit::write_map(map);
  ASSERT_FALSE(bytes.empty());
  const auto loaded = blit::load_tiled_map(bytes.data(), bytes.size()); ASSERT_TRUE(loaded);
  EXPECT_TRUE(loaded->flags.empty()); EXPECT_EQ(loaded->metadata, map.metadata);
  EXPECT_EQ(loaded->layers.at("tiles").tile_at({-50000,-2}), 300u);
  EXPECT_EQ(loaded->layers.at("tiles").tile_at({-49999,-2}), UINT32_MAX);
  EXPECT_EQ(loaded->layers.at("tiles").transform_at({-50000,-2}), 15);
  EXPECT_EQ(loaded->layers.at("tiles").tile_at({99999,99999}), 0u);
  EXPECT_FLOAT_EQ(loaded->layers.at("tiles").opacity, 0.25f);
  EXPECT_EQ(loaded->layers.at("tiles").tint, 0x12345678u);
  EXPECT_EQ(blit::write_map(*loaded), bytes);
  loaded->layers.at("tiles").add_flags(UINT32_MAX, 4);
  EXPECT_TRUE(loaded->has_flag({-49999,-2}, 4)); EXPECT_FALSE(loaded->has_flag({-50000,-2}, 4));
  ASSERT_TRUE(loaded->set_tile("tiles", {-7,-9}, 300, 12));
  EXPECT_EQ(loaded->layers.at("tiles").tile_at({-7,-9}), 300u);
  const auto count = loaded->layers.at("tiles").chunks.size();
  EXPECT_TRUE(loaded->set_tile("tiles", {-8,-9}, 0));
  EXPECT_EQ(loaded->layers.at("tiles").chunks.size(), count);
  EXPECT_FALSE(loaded->set_tile("tiles", {-7,-9}, 1001));
}

TEST(NativeMapCodec, RejectsMalformedOverflowingAndResourceExhaustingAssets) {
  blit::Map map({-1,2,2,1}); ASSERT_TRUE(map.set_cell_size({300,17}));
  map.tilesets = {{70000,300,"tiles.tileset.json","{}"}};
  map.add_layer("ground", {70000,70299}); map.layers.at("ground").transforms = {0,7};
  const auto bytes = blit::write_map(map); ASSERT_FALSE(bytes.empty());
  const auto loaded = blit::load_tiled_map(bytes.data(), bytes.size()); ASSERT_TRUE(loaded);
  EXPECT_EQ(loaded->cell_size().w, 300); EXPECT_EQ(loaded->tile_index({-1,2}), 0);
  EXPECT_EQ(loaded->layers.at("ground").tile_at({0,2}), 70299u);
  for(size_t size = 0; size < bytes.size(); ++size) EXPECT_FALSE(blit::load_tiled_map(bytes.data(), size));
  for(const auto corruption : {std::pair<size_t,uint8_t>{6,4}, {32,5}, {33,2}, {34,2}, {35,2}}) {
    auto invalid = bytes; invalid[corruption.first] = corruption.second;
    EXPECT_FALSE(blit::load_tiled_map(invalid.data(), invalid.size()));
  }
  auto invalid = bytes; invalid.push_back(0); EXPECT_FALSE(blit::load_tiled_map(invalid.data(), invalid.size()));
  EXPECT_FALSE(blit::load_tiled_map(bytes.data(), blit::MapCodecLimits::max_bytes + 1));
  map.projection.cell_width = INT32_MAX; EXPECT_TRUE(blit::write_map(map).empty());
  map.projection.cell_width = 300; map.tilesets[0] = {UINT32_MAX,2,"tiles.json",""}; EXPECT_TRUE(blit::write_map(map).empty());
  map.tilesets.clear(); map.layers.at("ground").transforms[1] = 8; EXPECT_TRUE(blit::write_map(map).empty());
  map.layers.at("ground").transforms[1] = 7; map.metadata.assign(1, char(0xff)); EXPECT_TRUE(blit::write_map(map).empty());
  map.metadata.clear(); map.bounds = {0,0,INT32_MAX,INT32_MAX}; EXPECT_TRUE(blit::write_map(map).empty());
}

TEST(NativeMapCodec, RejectsOverlappingChunksAndNonPreorderLayerParents) {
  blit::Map map({}); map.infinite = true; map.add_layer("a", {});
  auto &a = map.layers.at("a"); a.chunks = {{{-2,-2,2,1},{1,2},{0,0}},{{-1,-2,1,1},{3},{0}}};
  EXPECT_TRUE(blit::write_map(map).empty());
  a.chunks[1].bounds = {0,-2,1,1}; EXPECT_FALSE(blit::write_map(map).empty());
  a.chunks.clear(); a.kind = blit::MapLayerKind::Group;
  map.add_layer("b", {}); map.add_layer("c", {}); map.layers.at("c").parent = 0;
  EXPECT_TRUE(blit::write_map(map).empty());
}

TEST(NativeTileset, ReadsImageCollectionsTypedMetadataAndWideTimedReferences) {
  Json json = Json::parse(R"({
    "tile_width":30,"tile_height":17,"tile_offset":[-3,2],
    "pages":[{"image":"one.png","width":60,"height":34},{"image":"two.png","width":19,"height":11}],
    "tile_art":{
      "300":{"page":1,"source":[0,0,19,11],"offset":[2,-5],"metadata":{"class":"Lava"}},
      "4294967295":{"page":0,"source":[0,0,30,17]}
    },
    "properties":["solid"],"tiles":{"300":{"solid":true}},
    "animations":[{"name":"pulse","cell":300,"frames":[{"cell":4294967295,"duration_ms":70000},{"cell":300,"duration_ms":13}]}],
    "metadata":{"properties":[{"name":"damage","type":"int","value":7}]}
  })");
  sdk::TilesetDescriptor descriptor; ASSERT_EQ(sdk::read_tileset_descriptor(json,descriptor), nullptr);
  EXPECT_EQ(descriptor.tile_width,30); EXPECT_EQ(descriptor.tile_height,17);
  EXPECT_EQ(descriptor.tile_art.at(300).source, blit::Rect(0,0,19,11));
  EXPECT_TRUE(descriptor.properties.at("solid").test(300));
  EXPECT_EQ(sdk::tile_animation_frames(descriptor.animations,69999)[300],UINT32_MAX);
  EXPECT_EQ(sdk::tile_animation_frames(descriptor.animations,70000)[300],300u);
  EXPECT_EQ(sdk::tile_animation_frames(descriptor.animations,70013)[300],UINT32_MAX);
  EXPECT_EQ(sdk::tile_animation_frames(descriptor.animations,0)[70000],70000u);
  sdk::write_tileset_descriptor(json,descriptor);
  sdk::TilesetDescriptor reread; ASSERT_EQ(sdk::read_tileset_descriptor(json,reread),nullptr);
  EXPECT_EQ(reread.metadata,descriptor.metadata); EXPECT_EQ(reread.tile_art.at(300).metadata,descriptor.tile_art.at(300).metadata);
  auto invalid = json; invalid["tile_art"]["300"]["source"] = {0,0,20,11};
  EXPECT_NE(sdk::read_tileset_descriptor(invalid,reread),nullptr);
  EXPECT_EQ(reread.tile_art.at(300).source.w,19);
}

TEST(NativeTileProps, LoadsSparseFullWidthReferencesTransactionally) {
  std::vector<uint8_t> bytes{'B','T','P','2',42,0,0,0,0,0,0,0};
  put_word(bytes,2); put_word(bytes,70000); put_word(bytes,5); put_word(bytes,UINT32_MAX); put_word(bytes,8);
  sdk::TileProps props; ASSERT_TRUE(props.load(bytes.data(),bytes.size(),42));
  EXPECT_TRUE(props.has(70000,5)); EXPECT_TRUE(props.has(UINT32_MAX,8)); EXPECT_EQ(props.mask(0),0u);
  auto invalid = bytes; invalid[24] = 1; invalid[25] = invalid[26] = invalid[27] = 0;
  EXPECT_FALSE(props.load(invalid.data(),invalid.size(),42)); EXPECT_EQ(props.mask(UINT32_MAX),8u);
  EXPECT_FALSE(props.load(bytes.data(),bytes.size()-1,42)); EXPECT_EQ(props.mask(70000),5u);
}

TEST(NativeLogicalGrid, MovesAndStepsRectangularCellsWithoutProjectingCollision) {
  sdk::Transform2D position; sdk::BoxCollider2D box; box.width = 8; box.height = 6;
  position.x = 0; position.y = 18;
  const auto moved = sdk::move_against_tiles(position,box,blit::Vec2(100,0),4,3,blit::Size(30,18),
    [](blit::Point cell) { return cell == blit::Point(2,1); });
  EXPECT_TRUE(moved.hit_x); EXPECT_FLOAT_EQ(position.x,52); EXPECT_FLOAT_EQ(position.y,18);
  sdk::GridStepState state; state.cell = {-2,-1};
  const auto start = sdk::grid_box_origin(state.cell,blit::Size(30,18),box); position.x = start.x; position.y = start.y;
  const auto step = sdk::grid_step(state,position,box,sdk::StepDirection::right,blit::Size(30,18),100,
    blit::Rect(-4,-3,8,6),[](blit::Point) { return true; },100);
  EXPECT_TRUE(step.finished); EXPECT_EQ(state.cell,blit::Point(-1,-1));
  EXPECT_EQ(sdk::grid_cell(position,box,blit::Size(30,18)),blit::Point(-1,-1));
  sdk::RouteCell route; EXPECT_TRUE(sdk::centered_route_cell(4,3,blit::Size(30,18),45,27,route));
  EXPECT_EQ(route,(sdk::RouteCell{1,1}));
}

TEST(NativeMapArt, PreservesEveryOrthogonalRenderOrderAcrossDenseAndSparseAssets) {
  const std::vector<blit::TileRef> expected[4] = {{1,2,3,4},{3,4,1,2},{2,1,4,3},{4,3,2,1}};
  for(bool sparse : {false,true}) for(unsigned order = 0; order < 4; ++order) {
    blit::Map map({0,0,2,2}); map.render_order = blit::MapRenderOrder(order);
    map.add_layer("tiles", sparse ? std::vector<blit::TileRef>{} : std::vector<blit::TileRef>{1,2,3,4});
    if(sparse) map.layers.at("tiles").chunks = {
      {{1,1,1,1},{4},{0}},{{0,0,1,1},{1},{0}},{{0,1,1,1},{3},{0}},{{1,0,1,1},{2},{0}}};
    const auto bytes = blit::write_map(map);
    const auto loaded = blit::load_tiled_map(bytes.data(),bytes.size()); ASSERT_TRUE(loaded);
    EXPECT_EQ(unsigned(loaded->render_order),order);
    std::vector<blit::TileRef> actual;
    loaded->layers.at("tiles").for_each_visible_tile({0,0,16,16},{},
      [&](blit::Point,blit::TileRef ref,uint8_t,blit::Rect) { actual.push_back(ref); });
    EXPECT_EQ(actual,expected[order]);
  }
}

TEST(NativeMapProjection, TraversesObliqueArtAtTheTileOriginRatherThanItsSkewedCenter) {
  blit::Map map({0,0,1,1});
  map.projection.kind = Kind::Oblique; map.projection.skew_y = 1000;
  ASSERT_TRUE(map.set_cell_size({32,18}));
  map.add_layer("tiles",{1});
  std::vector<blit::TileRef> drawn;
  map.layers.at("tiles").for_each_visible_tile({0,0,32,18},{37,37},
    [&](blit::Point,blit::TileRef ref,uint8_t,blit::Rect) { drawn.push_back(ref); });
  EXPECT_EQ(drawn,(std::vector<blit::TileRef>{1}));
}

TEST(NativeMapProjection, PreservesWideInverseEndpointsThroughFiniteAndSparseCulling) {
  blit::Map finite({0,0,1,1});
  finite.projection.kind = Kind::Oblique; finite.projection.skew_x = 1000000000;
  ASSERT_TRUE(finite.set_cell_size({1,1})); finite.add_layer("tiles",{1});
  const auto candidates = finite.visible_cells({0,0,320,240});
  EXPECT_TRUE(candidates.contains({0,0})); EXPECT_TRUE(candidates.fits_cell_budget(1));
  size_t finite_drawn = 0;
  finite.layers.at("tiles").for_each_visible_tile({0,0,320,240},{},
    [&](blit::Point cell,blit::TileRef,uint8_t,blit::Rect) { EXPECT_EQ(cell,blit::Point(0,0)); ++finite_drawn; });
  EXPECT_EQ(finite_drawn,1u);

  blit::Map sparse({}); sparse.infinite = true; sparse.projection = finite.projection;
  sparse.add_layer("tiles",{});
  auto &layer = sparse.layers.at("tiles");
  layer.chunks = {{{0,0,1,1},{1},{0}},{{-2000000000,2,1,1},{2},{0}}};
  layer.prepare_draw_order();
  const auto wide = sparse.visible_cells({0,0,320,240});
  EXPECT_GT(wide.w,INT32_MAX); EXPECT_TRUE(wide.contains({0,0}));
  EXPECT_FALSE(wide.fits_cell_budget(262144));
  std::vector<blit::TileRef> refs;
  layer.for_each_visible_tile({0,0,320,240},{},
    [&](blit::Point,blit::TileRef ref,uint8_t,blit::Rect) { refs.push_back(ref); });
  EXPECT_EQ(refs,(std::vector<blit::TileRef>{1,2}));
  const blit::MapCellBounds whole{INT32_MIN,INT32_MIN,int64_t(UINT32_MAX)+1,int64_t(UINT32_MAX)+1};
  EXPECT_FALSE(whole.fits_cell_budget(UINT64_MAX));
}

TEST(NativeMapProjection, RebuildsCellSizeCachesAndRejectsUnrepresentableSparseResizeTransactionally) {
  blit::Map map({0,10,1,1}); map.projection.kind = Kind::Isometric;
  map.add_layer("tiles",{1}); ASSERT_TRUE(map.set_cell_size({8,100}));
  size_t drawn = 0;
  map.layers.at("tiles").for_each_visible_tile({-44,500,8,100},{},
    [&](blit::Point cell,blit::TileRef,uint8_t,blit::Rect) { EXPECT_EQ(cell,blit::Point(0,10)); ++drawn; });
  EXPECT_EQ(drawn,1u);
  blit::Map sparse({}); sparse.infinite = true; sparse.projection.kind = Kind::Isometric;
  sparse.add_layer("tiles",{}); auto &layer = sparse.layers.at("tiles");
  layer.chunks = {{{100000000,0,1,1},{1},{0}}}; layer.prepare_draw_order();
  const auto original_depth = layer.draw_cells.front().depth;
  EXPECT_FALSE(sparse.set_cell_size({65535,65535}));
  EXPECT_EQ(sparse.cell_size().w,8); EXPECT_EQ(layer.draw_cells.front().depth,original_depth);
}

TEST(NativeMapCodec, RejectsDenseStorageOnInfiniteMapsRatherThanOmittingStoredCells) {
  blit::Map map({0,0,1,1}); map.add_layer("tiles",{1});
  auto bytes = blit::write_map(map); ASSERT_FALSE(bytes.empty());
  bytes[35] = 1;
  EXPECT_FALSE(blit::load_tiled_map(bytes.data(),bytes.size()));
  map.infinite = true; EXPECT_TRUE(blit::write_map(map).empty());
}

TEST(NativeMapCodec, PreservesEmptyMetadataBindingsWithoutReservingOrShadowingTileReferences) {
  blit::Map map({0,0,1,1}); map.add_layer("tiles",{300});
  map.tilesets = {{0,0,"before.tileset.json","{\"class\":\"Rules\"}"},
                  {300,1,"art.tileset.json","{}"},{0,0,"after.tileset.json","{}"}};
  const auto bytes = blit::write_map(map); ASSERT_FALSE(bytes.empty());
  const auto loaded = blit::load_tiled_map(bytes.data(),bytes.size()); ASSERT_TRUE(loaded);
  EXPECT_EQ(loaded->tilesets.size(),3u); EXPECT_EQ(loaded->tilesets.front().metadata,map.tilesets.front().metadata);
  EXPECT_TRUE(loaded->set_tile("tiles",{0,0},300)); EXPECT_FALSE(loaded->set_tile("tiles",{0,0},1));
  loaded->tilesets.erase(loaded->tilesets.begin()+1);
  EXPECT_TRUE(blit::write_map(*loaded).empty());
  EXPECT_TRUE(loaded->set_tile("tiles",{0,0},0)); EXPECT_FALSE(blit::write_map(*loaded).empty());
  loaded->tilesets.front().first_ref = 1; EXPECT_TRUE(blit::write_map(*loaded).empty());
}

TEST(NativeTileset, PreservesMetadataOnlyCollectionsWithoutInventingAnImageOrDrawableDimensions) {
  Json json = {{"pages",Json::array()},{"tile_art",Json::object()},
    {"tile_width",0},{"tile_height",0},{"tile_size",0},
    {"metadata",{{"class","Rules"},{"properties",{{"damage",7}}}}}};
  sdk::TilesetDescriptor descriptor;
  ASSERT_EQ(sdk::read_tileset_descriptor(json,descriptor),nullptr);
  EXPECT_TRUE(descriptor.image.empty()); EXPECT_TRUE(descriptor.pages.empty()); EXPECT_TRUE(descriptor.tile_art.empty());
  EXPECT_EQ(descriptor.tile_width,0); EXPECT_EQ(descriptor.metadata["class"],"Rules");
  sdk::write_tileset_descriptor(json,descriptor);
  sdk::TilesetDescriptor loaded; ASSERT_EQ(sdk::read_tileset_descriptor(json,loaded),nullptr);
  EXPECT_EQ(loaded.metadata,descriptor.metadata); EXPECT_TRUE(loaded.image.empty());
  json["image"] = "art.png";
  EXPECT_NE(sdk::read_tileset_descriptor(json,loaded),nullptr);
}

TEST(NativeMapArt, SharesFractionalFitPlacementAndKeepsLargeOffsetCancellationExact) {
  blit::Map map({0,0,1,1}); ASSERT_TRUE(map.set_cell_size({4,4}));
  const blit::MapProjectionPoint fitted{4,8.0/3.0}, box{4,4};
  const auto tile = blit::map_tile_position(map.projection,{0,0},fitted,{},box);
  EXPECT_DOUBLE_EQ(tile.x,0); EXPECT_NEAR(tile.y,2.0/3.0,1e-14);
  const auto offset_tile = blit::map_tile_position(map.projection,{0,0},fitted,{4.0/3.0,-8.0/3.0},box);
  EXPECT_NEAR(offset_tile.x,4.0/3.0,1e-14); EXPECT_NEAR(offset_tile.y,-2,1e-14);
  const auto pivot = blit::map_art_pivot(box,fitted,{0,1});
  const auto quad = blit::map_art_quad({10,20},pivot,fitted,0,false);
  EXPECT_NEAR(quad[0].x,10,1e-6); EXPECT_NEAR(quad[0].y,16.0+2.0/3.0,1e-6);
  EXPECT_NEAR(quad[2].x,14,1e-6); EXPECT_NEAR(quad[2].y,20.0-2.0/3.0,1e-6);
  map.projection.origin = {-INT32_MAX,0};
  const auto cancelled = blit::map_tile_position(map.projection,{0,0},{1,1},{double(INT32_MAX),0});
  EXPECT_DOUBLE_EQ(cancelled.x,0);
  EXPECT_DOUBLE_EQ(map.logical_to_world_precise({double(INT32_MAX),0}).x,0);
  EXPECT_DOUBLE_EQ(map.world_to_logical_precise({0,0}).x,double(INT32_MAX));
}

TEST(NativeMapProjection, TraversesFractionalViewportsOutsideTheSignedPixelDomain) {
  blit::Map map({0,0,1,1}); ASSERT_TRUE(map.set_cell_size({2,2})); map.add_layer("tiles",{1});
  const blit::MapProjectionPoint offset{double(INT32_MAX),0}, size{2,2};
  const auto reach = blit::map_art_overhang(size,offset);
  EXPECT_GT(reach.x,double(INT32_MAX));
  const blit::MapProjectionRect camera{double(INT32_MAX)+1,0.5,2,2};
  size_t drawn = 0;
  map.layers.at("tiles").for_each_visible_tile(camera,reach,
    [&](blit::Point cell,blit::TileRef,uint8_t,blit::Rect) {
      const auto position = blit::map_tile_position(map.projection,cell,size,offset);
      const auto quad = blit::map_art_quad({position.x-camera.x,position.y-camera.y},{},size,0,false);
      EXPECT_FLOAT_EQ(quad[0].x,-1); EXPECT_FLOAT_EQ(quad[0].y,-0.5f); ++drawn;
    });
  EXPECT_EQ(drawn,1u);
}

TEST(NativeMapProjection, FractionalFittedAndRotatedArtUsesTheSameConservativeReachInEveryProjection) {
  for(auto kind : {Kind::Orthogonal,Kind::Isometric,Kind::Staggered,Kind::Hexagonal,Kind::Oblique}) {
    blit::Map map({0,0,1,1}); map.projection.kind = kind;
    map.projection.hex_side_length = 2; map.projection.skew_x = 17; map.projection.skew_y = 1000;
    ASSERT_TRUE(map.set_cell_size({4,4})); map.add_layer("tiles",{1});
    const blit::MapProjectionPoint fitted{4,8.0/3.0}, box{4,4}, offset{-0.25,4.0/3.0};
    const auto position = blit::map_tile_position(map.projection,{0,0},fitted,offset,box);
    const auto reach = blit::map_art_overhang(fitted,offset,box);
    for(uint8_t bits = 0; bits < (kind == Kind::Hexagonal ? 16 : 8); ++bits) {
      const auto quad = blit::map_art_quad(position,{},fitted,bits,kind==Kind::Hexagonal);
      double x = 0, y = 0;
      for(const auto &point : quad) { x += point.x * 0.25; y += point.y * 0.25; }
      size_t drawn = 0;
      map.layers.at("tiles").for_each_visible_tile({x-0.1,y-0.1,0.2,0.2},reach,
        [&](blit::Point,blit::TileRef,uint8_t,blit::Rect) { ++drawn; });
      EXPECT_EQ(drawn,1u);
    }
  }
}

TEST(NativeTileset, DeclaresImagelessTileMetadataIndependentlyOfArtAndRejectsMalformedDefinitions) {
  Json json = {{"tile_metadata",{{"70000",{{"class","Trigger"},{"properties",{{"damage",7}}}}},
                                  {"4294967295",Json::object()}}},
               {"tile_width",0},{"tile_height",0},{"pages",Json::array()}};
  sdk::TilesetDescriptor descriptor; ASSERT_EQ(sdk::read_tileset_descriptor(json,descriptor),nullptr);
  EXPECT_TRUE(descriptor.tile_art.empty()); EXPECT_EQ(descriptor.tile_metadata.at(70000)["class"],"Trigger");
  EXPECT_TRUE(descriptor.tile_metadata.count(UINT32_MAX));
  sdk::write_tileset_descriptor(json,descriptor);
  sdk::TilesetDescriptor loaded; ASSERT_EQ(sdk::read_tileset_descriptor(json,loaded),nullptr);
  EXPECT_EQ(loaded.tile_metadata,descriptor.tile_metadata);
  auto invalid = json; invalid["tile_metadata"]["0"] = Json::object();
  EXPECT_NE(sdk::read_tileset_descriptor(invalid,loaded),nullptr);
  EXPECT_EQ(loaded.tile_metadata,descriptor.tile_metadata);
  invalid = json; invalid["tile_metadata"]["70000"] = 1;
  EXPECT_NE(sdk::read_tileset_descriptor(invalid,loaded),nullptr);
}

TEST(NativeMapCodec, DoesNotWrapUnrepresentableDenseIndicesOn32BitTargets) {
  blit::Map map({-100000,-100000,200000,200000});
  EXPECT_EQ(map.tile_index({-99999,-100000}),1);
  EXPECT_EQ(map.tile_index({0,0}),-1);
  EXPECT_EQ(map.tile_index({99999,99999}),-1);
}

TEST(NativeMapAssociation, ReadsNativeMapMarkersIndependentlyOfSceneTitle) {
  for(const auto scene : {
      "scene 1 World\n# blit-map maps/world.map\nentity player\n",
      "scene 1 Tiled\n# blit-map maps/world.map\n",
      "scene 1 \"A quoted world\"\r\n# blit-map maps/world.map\r\n",
      "scene\t1\tWorld\n# blit-map maps/world.map"})
    EXPECT_EQ(blit::scene_map_path(scene),"maps/world.map");
  for(const auto scene : {
      "scene 2 World\n# blit-map maps/world.map\n",
      "scene 10 World\n# blit-map maps/world.map\n",
      "scene 1\n# blit-map maps/world.map\n",
      "scene 1 # no title\n# blit-map maps/world.map\n",
      "snapshot 1 World\n# blit-map maps/world.map\n",
      "scene 1 World\nentity player\n# blit-map maps/world.map\n",
      "scene 1 World\n# blit-map\n",
      "scene 1 World"})
    EXPECT_TRUE(blit::scene_map_path(scene).empty());
}

TEST(NativeMapTexture, MatchesContinuousPrimaryBrushPhaseAcrossViewScales) {
  struct Case { double scale; int width, first_y, rows; const char *samples; };
  const Case cases[] = {{1,8,1,1,"BRBRBRBR"},{2,16,2,2,"BRRBBRRBBRRBBRRB"},{0.75,6,1,1,"RBRRBR"}};
  for(const auto &item : cases) {
    std::vector<std::string> rows(5,std::string(item.width,'.'));
    blit::for_each_map_texture_pixel({2,1},{0.5,1},{0,0,8,2},{0,0,item.width,5},{},item.scale,true,false,
      [&](blit::Point pixel,blit::Point sample) {
        EXPECT_EQ(sample.y,0); ASSERT_LT(pixel.y,5); ASSERT_LT(pixel.x,item.width);
        rows[size_t(pixel.y)][size_t(pixel.x)] = sample.x ? 'B' : 'R';
      });
    for(size_t y = 0; y < rows.size(); ++y)
      EXPECT_EQ(rows[y],int(y) >= item.first_y && int(y) < item.first_y+item.rows ?
        std::string(item.samples) : std::string(item.width,'.'));
  }
}

TEST(NativeMapTexture, BoundsOnePixelNegativeBrushWorkByOutputPixelsAtStrongZoomOut) {
  for(const auto scale : {1.0,0.125}) {
    const int extent = int(64*scale);
    size_t visited = 0;
    blit::for_each_map_texture_pixel({1,1},{-0.5,-0.5},{0,0,64,64},{0,0,extent,extent},{},scale,true,true,
      [&](blit::Point pixel,blit::Point source) {
        EXPECT_EQ(source,blit::Point(0,0)); EXPECT_GE(pixel.x,0); EXPECT_LT(pixel.x,extent);
        EXPECT_GE(pixel.y,0); EXPECT_LT(pixel.y,extent); ++visited;
      });
    EXPECT_EQ(visited,size_t(extent)*extent);
  }
}

TEST(NativeMapTexture, ClipsDestinationWithoutRestartingSourceAtAnImageCopyBoundary) {
  std::vector<blit::Point> samples;
  blit::for_each_map_texture_pixel({2,1},{0.5,1},{0,0,8,2},{3,2,5,1},{},2,true,false,
    [&](blit::Point pixel,blit::Point source) {
      EXPECT_EQ(pixel,blit::Point(int(samples.size())+3,2)); samples.push_back(source);
    });
  EXPECT_EQ(samples,(std::vector<blit::Point>{{1,0},{1,0},{0,0},{0,0},{1,0}}));
}
