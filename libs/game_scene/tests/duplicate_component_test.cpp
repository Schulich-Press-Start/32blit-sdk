// A game that still registers its own Door, from before Door was built in. It has its own
// executable because the clash makes every GameScene::open() in the program fail.
#include "game_scene.hpp"
#include "module_test_api.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
  struct Door {
    char scene[sdk::path_field_size];
    char arrival[sdk::string_field_size];
  };
  SDK_COMPONENT(Door, scene, arrival);
}

TEST(DuplicateComponent, OpenFailsAndNamesTheClash) {
  namespace fs = std::filesystem;
  const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
  const auto root = fs::temp_directory_path() / ("blit-duplicate-component-test-" + std::to_string(stamp));
  ASSERT_TRUE(fs::create_directories(root));
  std::ofstream(root / "blit-project.json", std::ios::binary) << R"({"scene":"main.scene"})";
  std::ofstream(root / "main.scene", std::ios::binary) << "scene 1 Empty\n";
  const auto previous = fs::current_path();
  fs::current_path(root);

  ASSERT_NE(sdk::duplicate_component_name(), nullptr);
  EXPECT_STREQ(sdk::duplicate_component_name(), "Door");
  sdk::GameScene game{8};
  module_test::reset_log();
  EXPECT_FALSE(game.open());
  EXPECT_EQ(module_test::log_count, 1);
  EXPECT_NE(module_test::last_log.find("Two components are named Door"), std::string::npos);

  fs::current_path(previous);
  std::error_code ignored;
  fs::remove_all(root, ignored);
}
