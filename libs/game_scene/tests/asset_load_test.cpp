#include "font_asset.hpp"
#include "game_scene.hpp"
#include "module_test_api.hpp"
#include "ui_screen.hpp"
#include "vfx.hpp"
#include "world_ui_panel.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
  namespace fs = std::filesystem;

  // A minimal scene project, opened from the working directory as games do.
  class OpenProject : public testing::Test {
  protected:
    void SetUp() override {
      const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
      root = fs::temp_directory_path() / ("blit-asset-load-test-" + std::to_string(stamp));
      ASSERT_TRUE(fs::create_directories(root / "assets"));
      put("blit-project.json", R"({"scene":"main.scene"})");
      put("main.scene", "scene 1 Empty\n");
      put("assets/menu.ui.json",
          R"({"width":40,"height":24,"widgets":[{"id":"start","kind":"button","x":0,"y":0,"w":8,"h":8}]})");
      fs::current_path(root);
      ASSERT_TRUE(game.open());
      module_test::reset_log();
    }
    void TearDown() override {
      fs::current_path(previous);
      std::error_code ignored;
      fs::remove_all(root, ignored);
    }
    void put(const char *path, const char *text) {
      std::ofstream out(root / path, std::ios::binary);
      out << text;
      out.close();
      ASSERT_TRUE(out);
    }

    fs::path previous = fs::current_path(), root;
    sdk::GameScene game{8};
  };
}

TEST_F(OpenProject, UiScreenLoadsAProjectRelativeLayout) {
  sdk::UiScreen screen;
  ASSERT_TRUE(screen.load("assets/menu.ui.json", game));
  EXPECT_EQ(screen.focused_id(), "start");
  EXPECT_TRUE(screen.last_error().empty());
  EXPECT_EQ(module_test::log_count, 0);
}

TEST_F(OpenProject, MissingAssetsReportTheirPathInLastErrorAndLogOnce) {
  sdk::UiScreen screen;
  ASSERT_TRUE(screen.load("assets/menu.ui.json", game));
  EXPECT_FALSE(screen.load("assets/missing.ui.json", game));
  EXPECT_NE(screen.last_error().find("assets/missing.ui.json"), std::string::npos);
  EXPECT_EQ(screen.focused_id(), "start");
  EXPECT_EQ(module_test::log_count, 1);
  EXPECT_NE(module_test::last_log.find(screen.last_error()), std::string::npos);

  sdk::WorldUiPanel panel;
  EXPECT_FALSE(panel.load("assets/missing.ui.json", game));
  sdk::FontAsset font;
  EXPECT_FALSE(font.load("assets/missing.font", game));
  sdk::Vfx vfx;
  EXPECT_FALSE(vfx.load("assets/missing.vfx.json", game));
  EXPECT_EQ(module_test::log_count, 4);
  EXPECT_NE(font.last_error().find("assets/missing.font"), std::string::npos);
  EXPECT_NE(vfx.last_error().find("assets/missing.vfx.json"), std::string::npos);
}

TEST_F(OpenProject, OpenFailsAndLogsWhenAComponentPoolCannotAttach) {
  sdk::ComponentPool<sdk::Door> too_large(game.world, static_cast<uint16_t>(game.world.capacity() + 1));
  ASSERT_FALSE(game.world.valid());
  EXPECT_FALSE(game.open());
  EXPECT_EQ(module_test::log_count, 1);
  EXPECT_NE(module_test::last_log.find("component pool"), std::string::npos);
}
