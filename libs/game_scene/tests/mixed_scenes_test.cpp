// One 3D game with 2D and 3D scenes: what a scene change shows, what it leaves behind, and what a failed one keeps.
#include "scene_3d_game.hpp"
#include "../../tests/support/api_stub.hpp"
#include "audio/audio.hpp"
#include "engine/update_hooks.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
  blit::AudioChannel channels[CHANNEL_COUNT];
  const blit::APIConst test_api = [] {
    auto api = test_support::make_api();
    api.channels = channels;
    return api;
  }();
}
BLIT_TEST_API(test_api)

namespace {
  namespace fs = std::filesystem;
  using Mode = sdk::ReprojectionMode3D;
  constexpr unsigned char red_png[]{137,80,78,71,13,10,26,10,0,0,0,13,73,72,68,82,0,0,0,2,0,0,0,2,8,6,0,0,0,114,182,13,36,0,0,0,17,73,68,65,84,120,156,99,248,207,192,240,31,132,25,96,12,0,71,202,7,249,103,89,110,183,0,0,0,0,73,69,78,68,174,66,96,130};
  constexpr char quad[] = R"({"version":1,"vertices":[[-1,-1,0,0,0,1,0,1],[1,-1,0,0,0,1,1,1],[1,1,0,0,0,1,1,0],[-1,1,0,0,0,1,0,0]],)"
    R"("primitives":[{"indices":[0,1,2,0,2,3]}]})";
  // Everything of a 3D scene that could stay behind.
  constexpr char room[] = "scene 1 Room\nentity camera\n Transform3D z=5\n Camera3D\n PostFx3D vignette=1 tint_g=90\n"
    "entity sky\n Sky3D\n Fog3D start=1 end=8\n Weather3D amount=1\nentity sun\n Transform3D y=4\n Light3D\n"
    "entity box\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json\n"
    "entity tone\n Transform3D\n AudioEmitter3D clip=assets/tone.wav loop=true play_on_start=true spatial=false\n";
  constexpr char minigame[] = "scene 1 Minigame\nentity view\n Transform2D x=90 y=40\n Camera2D\n"
    "entity ship\n Transform2D x=70 y=30\n Sprite asset=assets/red\n BoxCollider2D width=2 height=2\n"
    "entity rock\n Transform2D x=71 y=30\n BoxCollider2D width=2 height=2\n";

  std::string tone() {
    std::string wav = "RIFF";
    const auto le = [&](uint32_t n, unsigned count) { for(unsigned i = 0; i < count; ++i) wav += char(n >> (8 * i)); };
    le(42, 4); wav += "WAVEfmt "; le(16, 4); le(1, 2); le(1, 2); le(22050, 4); le(44100, 4); le(2, 2); le(16, 2);
    wav += "data"; le(6, 4); le(1024, 2); le(1024, 2); le(1024, 2);
    return wav;
  }

  using Pixels = std::vector<uint16_t>;
  int loads = 0;
  void count_load() { ++loads; }

  class MixedScenes : public testing::TestWithParam<Mode> {
  protected:
    void SetUp() override {
      const auto stamp = std::chrono::high_resolution_clock::now().time_since_epoch().count();
      root = fs::temp_directory_path() / ("blit-mixed-" + std::to_string(stamp) + "-" + std::to_string(int(GetParam())));
      fs::create_directories(root / "assets");
      put("assets/red.png", std::string(reinterpret_cast<const char *>(red_png), sizeof(red_png)));
      put("assets/red.sprite.json", R"({"image":"assets/red.png","frame_width":2,"frame_height":2,"clips":{}})");
      put("assets/red.tileset.json", R"({"tile_width":16,"tile_height":16,"pages":[{"image":"assets/red.png"}],"tile_art":{"1":{"page":0,"source":[0,0,2,2]}}})");
      put("assets/quad.mesh.json", quad);
      put("assets/tone.wav", tone());
      put("blit-project.json", std::string(R"({"scene":"room.scene","frame_mode":")") + sdk::reprojection_mode_name(GetParam()) + "\"}");
      put("room.scene", room);
      put("minigame.scene", minigame);
      put("both.scene", std::string(room) + std::string(minigame).substr(std::string(minigame).find('\n') + 1));
      // Every other cell is empty, so the background shows too.
      blit::Map map({0, 0, 20, 10});
      map.set_cell_size({16, 16});
      map.tilesets = {{1, 1, "assets/red.tileset.json", "{}"}};
      std::vector<blit::TileRef> tiles(200);
      for(size_t i = 0; i < tiles.size(); i += 2) tiles[i] = 1;
      map.add_layer("ground", std::move(tiles));
      const auto bytes = blit::write_map(map);
      for(const char *name : {"minigame.map", "both.map"}) put(name, std::string(reinterpret_cast<const char *>(bytes.data()), bytes.size()));
      previous = fs::current_path();
      fs::current_path(root);
      test_support::clock_ms = 1000;
      loads = 0;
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

    // One update and one frame, drawn in the order of the scene-game template.
    static Pixels frame(sdk::GameScene &game, sdk::GameScene3D *view) {
      const auto interval = test_support::clock_ms;
      blit::detail::begin_fixed_update(interval, 10);
      test_support::clock_ms += 10;
      game.update(interval);
      blit::detail::end_fixed_update(interval, 10);
      const blit::Size size(sdk::Renderer3D::screen_width(), sdk::Renderer3D::screen_height());
      Pixels pixels(size_t(size.w) * size.h);
      blit::Surface surface(reinterpret_cast<uint8_t *>(pixels.data()), blit::PixelFormat::RGB565, size);
      surface.pen = blit::Pen(16, 25, 45);
      surface.clear();
      if(view) EXPECT_TRUE(view->render_or_report(surface));
      blit::Point origin;
      game.camera_origin("view", size, origin);
      EXPECT_TRUE(game.draw_to(surface, test_support::clock_ms, origin));
      return pixels;
    }

    // What a game built without 3D draws.
    static Pixels in_a_2d_game() {
      sdk::GameScene game{64};
      EXPECT_TRUE(game.open(nullptr, "minigame.scene"));
      return frame(game, nullptr);
    }

    fs::path previous, root;
  };

  TEST_P(MixedScenes, A2dSceneOfA3dGameLooksAndSoundsLikeOneOfA2dGame) {
    const auto expected = in_a_2d_game();
    sdk::GameScene game{64};
    sdk::GameScene3D view{game};
    ASSERT_TRUE(game.open(count_load));
    for(int i = 0; i < 4; ++i) EXPECT_NE(frame(game, &view), expected);
    EXPECT_TRUE(blit::is_audio_playing());
    const auto old = game.world.find("box");
    for(int round = 1; round <= 3; ++round) {
      ASSERT_TRUE(game.change_scene("minigame.scene"));
      EXPECT_EQ(loads, 2 * round);
      EXPECT_FALSE(game.world.alive(old));
      EXPECT_FALSE(blit::is_audio_playing());
      EXPECT_EQ(view.scene().stats().active_draws, 0u);
      for(int i = 0; i < 4; ++i) EXPECT_EQ(frame(game, &view), expected);
      EXPECT_EQ(game.sweep(game.world.find("ship"), blit::Vec2(4, 0)).kind, sdk::SceneHitKind::Entity);
      ASSERT_TRUE(game.change_scene("room.scene"));
      EXPECT_TRUE(blit::is_audio_playing());
      EXPECT_NE(frame(game, &view), expected);
    }
  }

  TEST_P(MixedScenes, TheFirstFrameAfterAChangeShowsTheNewScene) {
    put("empty.scene", "scene 1 Other\nentity camera\n Transform3D z=5\n Camera3D\nentity far\n Transform3D x=900\n MeshRenderer3D mesh=assets/quad.mesh.json\n");
    sdk::GameScene fresh{64};
    Pixels expected;
    {
      sdk::GameScene3D view{fresh};
      ASSERT_TRUE(fresh.open(nullptr, "empty.scene"));
      expected = frame(fresh, &view);
    }
    sdk::GameScene game{64};
    sdk::GameScene3D view{game};
    ASSERT_TRUE(game.open());
    for(int i = 0; i < 4; ++i) frame(game, &view);
    ASSERT_TRUE(game.change_scene("empty.scene"));
    EXPECT_EQ(frame(game, &view), expected);
    ASSERT_TRUE(game.change_scene("room.scene"));
    frame(game, &view);
    ASSERT_TRUE(game.change_scene("minigame.scene"));
    frame(game, &view);
    ASSERT_TRUE(game.change_scene("empty.scene"));
    EXPECT_EQ(frame(game, &view), expected);
  }

  TEST_P(MixedScenes, AGameCanStartIn2dAndASceneCanHoldBoth) {
    const auto flat = in_a_2d_game();
    sdk::GameScene game{64};
    sdk::GameScene3D view{game};
    ASSERT_TRUE(game.open(nullptr, "minigame.scene"));
    EXPECT_EQ(frame(game, &view), flat);
    ASSERT_TRUE(game.change_scene("room.scene"));
    const auto solid = frame(game, &view);
    ASSERT_TRUE(game.change_scene("both.scene"));
    const auto both = frame(game, &view);
    EXPECT_NE(both, solid);
    // The map and its sprites lie over the 3D picture, which shows wherever a 2D game shows its background.
    uint16_t background = 0;
    blit::Surface cleared(reinterpret_cast<uint8_t *>(&background), blit::PixelFormat::RGB565, blit::Size(1, 1));
    cleared.pen = blit::Pen(16, 25, 45);
    cleared.clear();
    size_t drawn = 0, room_shows = 0;
    for(size_t i = 0; i < both.size(); ++i) {
      if(flat[i] != background) { ++drawn; EXPECT_EQ(both[i], flat[i]); }
      else room_shows += both[i] != background;
    }
    EXPECT_GT(drawn, 0u);
    EXPECT_GT(room_shows, both.size() * 9 / 10);
  }

  TEST_P(MixedScenes, AFailedChangeKeepsThePictureTheSoundAndTheWorld) {
    put("broken.scene", "scene 1 Broken\nentity camera\n Transform3D z=5\n Camera3D\nentity box\n Transform3D\n MeshRenderer3D mesh=assets/gone.mesh.json\n");
    put("nonsense.scene", "this is not a scene\n");
    sdk::GameScene game{64};
    sdk::GameScene3D view{game};
    EXPECT_FALSE(game.change_scene("minigame.scene"));
    // Weather and clouds move, so the picture compared here has none.
    put("room.scene", "scene 1 Still\nentity camera\n Transform3D z=5\n Camera3D\nentity box\n Transform3D\n MeshRenderer3D mesh=assets/quad.mesh.json\n"
      "entity tone\n Transform3D\n AudioEmitter3D clip=assets/tone.wav loop=true play_on_start=true spatial=false\n");
    ASSERT_TRUE(game.open(count_load));
    frame(game, &view);
    const auto before = frame(game, &view);
    const auto box = game.world.find("box");
    for(const char *scene : {"missing.scene", "broken.scene", "nonsense.scene", "minigame.map", ""}) {
      EXPECT_FALSE(game.change_scene(scene)) << scene;
      EXPECT_TRUE(game.world.alive(box) && blit::is_audio_playing()) << scene;
      EXPECT_EQ(frame(game, &view), before) << scene;
      EXPECT_EQ(loads, 1);
    }
    // The current scene starts again.
    game.world.get<sdk::Transform3D>(box)->x = 3;
    ASSERT_TRUE(game.change_scene("room.scene"));
    EXPECT_EQ(loads, 2);
    EXPECT_EQ(game.world.get<sdk::Transform3D>(game.world.find("box"))->x, 0);
    EXPECT_EQ(frame(game, &view), before);
  }

  INSTANTIATE_TEST_SUITE_P(FrameModes, MixedScenes, testing::Values(Mode::Off, Mode::Overlap, Mode::Always, Mode::Adaptive),
                           [](const auto &info) { return std::string(sdk::reprojection_mode_name(info.param)); });
}
