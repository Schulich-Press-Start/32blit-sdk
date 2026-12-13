#include "game_scene.hpp"
#include "grid_walker.hpp"
#include "../../tests/support/api_stub.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace { const blit::APIConst test_api = test_support::make_api(); }
BLIT_TEST_API(test_api)

namespace {
  namespace fs = std::filesystem;
  constexpr unsigned char red_png[]{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,8,6,0,0,0,114,182,13,36,0,0,0,17,73,68,65,84,120,156,99,248,207,192,240,31,132,25,96,12,0,71,202,7,249,103,89,110,183,0,0,0,0,73,69,78,68,174,66,96,130};
  constexpr char solid_tileset[] =
    R"({"tile_width":0,"tile_height":0,"pages":[],"tile_art":{},"properties":["solid"],"tiles":{"1":{"solid":true}}})";
  constexpr int steps_per_cell = 200 / int(blit::update_interval_ms);

  // on_loaded is a plain function, so the walker under test is reached through these.
  sdk::GameScene *loaded_game = nullptr;
  sdk::GridWalker *loaded_walker = nullptr;
  void place_player() { loaded_walker->place(*loaded_game, "player"); }

  class GameSceneGameplay : public testing::Test {
  protected:
    void SetUp() override {
      // ctest runs each test in its own process at the same moment, so the name keeps their folders apart.
      const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
      const std::string name = testing::UnitTest::GetInstance()->current_test_info()->name();
      root = fs::temp_directory_path() / ("blit-gameplay-" + name + "-" + std::to_string(stamp));
      fs::create_directories(root / "assets");
      put("assets/solid.tileset.json", solid_tileset);
      put("assets/red.png", std::string(reinterpret_cast<const char *>(red_png), sizeof(red_png)));
      put("assets/red.sprite.json", R"({"image":"assets/red.png","frame_width":2,"frame_height":2,"clips":{}})");
      put("blit-project.json", R"({"scene":"main.scene"})");
      previous = fs::current_path();
      fs::current_path(root);
      test_support::clock_ms = 1000;
      loaded_game = &game;
      loaded_walker = &walker;
    }
    void TearDown() override {
      fs::current_path(previous);
      std::error_code error;
      fs::remove_all(root, error);
    }

    void put(const char *path, const std::string &text) {
      std::ofstream out(root / path, std::ios::binary);
      out.write(text.data(), std::streamsize(text.size()));
    }

    // A finite map of `columns` x `rows` tiles; a 1 in `tiles` is solid. Tiles are `tile` px square
    // unless `tile_height` is given.
    void map(const char *path, int columns, int rows, int tile, std::vector<blit::TileRef> tiles, int tile_height = 0) {
      blit::Map map({0, 0, columns, rows});
      ASSERT_TRUE(map.set_cell_size({tile, tile_height ? tile_height : tile}));
      map.tilesets = {{1, 1, "assets/solid.tileset.json", "{}"}};
      map.add_layer("ground", std::move(tiles));
      const auto bytes = blit::write_map(map);
      put(path, std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
    }

    // Walk with a held direction until the step lands or the budget runs out.
    void walk(blit::Direction direction, int updates = steps_per_cell) {
      for(int i = 0; i < updates; ++i) walker.update(game, "player", direction);
    }

    const sdk::Transform2D &player() { return *game.position("player"); }

    sdk::GameScene game{16};
    sdk::GridWalker walker;
    fs::path previous, root;
  };

  constexpr char player_entity[] = "entity player\n Transform2D x=16 y=0\n BoxCollider2D width=16 height=16\n";
}

TEST_F(GameSceneGameplay, WalkerStepsAcrossAMapSeamIntoTheConnectedScene) {
  map("main.map", 2, 1, 16, {0, 0});
  map("east.map", 2, 1, 16, {0, 0});
  put("main.map.json", R"({"connections":{"east":{"scene":"east.scene"}}})");
  put("main.scene", std::string("scene 1 Main\n") + player_entity);
  put("east.scene", std::string("scene 1 East\n") + player_entity + "entity east_marker\n Transform2D\n");
  ASSERT_TRUE(game.open(place_player));
  walk(blit::Direction::right);
  ASSERT_TRUE(game.position("east_marker"));
  EXPECT_FLOAT_EQ(player().x, 0);
  EXPECT_EQ(walker.state.cell, blit::Point(0, 0));
}

namespace {
  struct SeamLog {
    std::vector<uint32_t> approaching;
    int crossed = 0;
  };
  void seam_approaching(void *context, uint32_t ms) noexcept {
    static_cast<SeamLog *>(context)->approaching.push_back(ms);
  }
  void seam_crossed(void *context) noexcept { ++static_cast<SeamLog *>(context)->crossed; }
}

TEST_F(GameSceneGameplay, SeamHooksCountDownTheStepAndReportTheCrossing) {
  map("main.map", 2, 1, 16, {0, 0});
  map("east.map", 2, 1, 16, {0, 0});
  put("main.map.json", R"({"connections":{"east":{"scene":"east.scene"}}})");
  put("main.scene", std::string("scene 1 Main\n") + player_entity);
  put("east.scene", std::string("scene 1 East\n") + player_entity);
  ASSERT_TRUE(game.open(place_player));
  SeamLog log;
  game.set_seam_hooks({&log, seam_approaching, seam_crossed});
  walk(blit::Direction::right);
  EXPECT_EQ(log.crossed, 1);
  ASSERT_EQ(log.approaching.size(), size_t(steps_per_cell));
  EXPECT_EQ(log.approaching.front(), uint32_t(walker.step_ms));
  for(size_t i = 1; i < log.approaching.size(); ++i) EXPECT_LT(log.approaching[i], log.approaching[i - 1]);
  // A step inside the new map is not a seam.
  walk(blit::Direction::right);
  EXPECT_EQ(log.crossed, 1);
  EXPECT_EQ(log.approaching.size(), size_t(steps_per_cell));
}

TEST_F(GameSceneGameplay, WalkerStaysCentredWhenTheNeighbourCellIsSolid) {
  map("main.map", 2, 1, 16, {0, 0});
  map("east.map", 2, 1, 16, {1, 0});
  put("main.map.json", R"({"connections":{"east":{"scene":"east.scene"}}})");
  put("main.scene", std::string("scene 1 Main\n") + player_entity);
  put("east.scene", std::string("scene 1 East\n") + player_entity);
  ASSERT_TRUE(game.open(place_player));
  const auto result = walker.update(game, "player", blit::Direction::right);
  EXPECT_TRUE(result.blocked);
  EXPECT_FALSE(result.started);
  EXPECT_EQ(walker.state.moving, blit::Direction::none);
  EXPECT_EQ(walker.state.facing, blit::Direction::right);
  EXPECT_FLOAT_EQ(player().x, 16);
}

TEST_F(GameSceneGameplay, LargeWalkCellIsBlockedByAnyOneOfItsTiles) {
  // 8 px tiles under 16 px walk cells; only the lower-right tile of cell (1, 0) is solid.
  map("main.map", 4, 4, 8, {0, 0, 0, 0,
                            0, 0, 0, 1,
                            0, 0, 0, 0,
                            0, 0, 0, 0});
  put("main.scene", "scene 1 Main\nentity player\n Transform2D\n BoxCollider2D width=16 height=16\n");
  walker.cell_size = 16;
  ASSERT_TRUE(game.open(place_player));
  EXPECT_TRUE(walker.update(game, "player", blit::Direction::right).blocked);
  EXPECT_TRUE(walker.update(game, "player", blit::Direction::down).started);
}

TEST_F(GameSceneGameplay, WalkerStepsEachAxisByItsOwnCellSizeOnNonSquareTiles) {
  // 16 x 8 px tiles; the tile two rows below the player is solid.
  map("main.map", 2, 4, 16, {0, 0,
                             0, 0,
                             1, 0,
                             0, 0}, 8);
  put("main.scene", "scene 1 Main\nentity player\n Transform2D\n BoxCollider2D width=16 height=8\n");
  ASSERT_TRUE(game.open(place_player));
  walk(blit::Direction::down);
  EXPECT_EQ(walker.state.cell, blit::Point(0, 1));
  EXPECT_FLOAT_EQ(player().y, 8);
  EXPECT_EQ(game.cell_at(player()), walker.state.cell);
  EXPECT_TRUE(walker.update(game, "player", blit::Direction::down).blocked);
  walk(blit::Direction::right);
  EXPECT_EQ(walker.state.cell, blit::Point(1, 1));
  EXPECT_FLOAT_EQ(player().x, 16);
  walk(blit::Direction::down);
  walk(blit::Direction::down);
  EXPECT_EQ(walker.state.cell, blit::Point(1, 3));
  EXPECT_TRUE(walker.update(game, "player", blit::Direction::down).blocked);
}

TEST_F(GameSceneGameplay, HeldDirectionIsIgnoredAfterPlacementUntilReleased) {
  map("main.map", 3, 1, 16, {0, 0, 0});
  put("main.scene", "scene 1 Main\nentity player\n Transform2D\n BoxCollider2D width=16 height=16\n");
  walker.hold_until_released = true;
  ASSERT_TRUE(game.open(place_player));
  EXPECT_FALSE(walker.update(game, "player", blit::Direction::right).started);
  EXPECT_EQ(walker.state.moving, blit::Direction::none);
  walker.update(game, "player", blit::Direction::none);
  EXPECT_TRUE(walker.update(game, "player", blit::Direction::right).started);
}

TEST_F(GameSceneGameplay, CameraCentresANarrowMapAndClampsAWideOne) {
  map("main.map", 4, 2, 8, {0, 0, 0, 0, 0, 0, 0, 0});
  put("main.scene", "scene 1 Main\nentity camera\n Transform2D x=32 y=0\n Camera2D\n");
  ASSERT_TRUE(game.open());
  blit::Point origin;
  ASSERT_TRUE(game.camera_origin("camera", blit::Size(64, 64), origin));
  EXPECT_EQ(origin, blit::Point(-16, -24));
  ASSERT_TRUE(game.camera_origin("camera", blit::Size(16, 8), origin));
  EXPECT_EQ(origin, blit::Point(16, 0));
}

TEST_F(GameSceneGameplay, HiddenSpriteIsNotDrawnButItsColliderStillBlocks) {
  put("main.scene", "scene 1 Main\nentity crate\n Transform2D x=2 y=2\n Sprite asset=assets/red visible=false\n"
      " BoxCollider2D width=2 height=2\n");
  ASSERT_TRUE(game.open());
  std::vector<uint8_t> pixels(8 * 8 * 4);
  blit::Surface frame(pixels.data(), blit::PixelFormat::RGBA, {8, 8});
  ASSERT_TRUE(game.draw_to(frame, 1000));
  for(const uint8_t value : pixels) ASSERT_EQ(value, 0);
  const auto hit = game.sweep(sdk::Box{0, 2, 1, 3}, blit::Vec2(8, 0));
  EXPECT_EQ(hit.kind, sdk::SceneHitKind::Entity);

  game.world.get<sdk::Sprite>(game.world.find("crate"))->visible = true;
  ASSERT_TRUE(game.draw_to(frame, 1000));
  EXPECT_NE(pixels[(2 * 8 + 2) * 4], 0);
}

TEST_F(GameSceneGameplay, EntitySweepUsesTheMoversOwnMask) {
  put("main.scene", "scene 1 Main\nentity mover\n Transform2D x=0 y=0\n BoxCollider2D width=2 height=2 mask=2\n"
      "entity coin\n Transform2D x=3 y=0\n BoxCollider2D width=2 height=2 category=0\n"
      "entity wall\n Transform2D x=6 y=0\n BoxCollider2D width=2 height=2 category=1\n");
  ASSERT_TRUE(game.open());
  const auto hit = game.sweep(game.world.find("mover"), blit::Vec2(10, 0));
  EXPECT_EQ(hit.kind, sdk::SceneHitKind::Entity);
  EXPECT_EQ(hit.entity.index(), game.world.find("wall").index());
}
