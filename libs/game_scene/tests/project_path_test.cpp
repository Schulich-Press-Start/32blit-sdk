#include "project_path.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

namespace {
  namespace fs = std::filesystem;

  class ProjectPath : public testing::Test {
  protected:
    void SetUp() override {
      const auto *info = testing::UnitTest::GetInstance()->current_test_info();
      base = fs::temp_directory_path() / (std::string("blit-project-path-") + info->name());
      fs::remove_all(base);
      fs::create_directories(base / "project" / "sub");
      fs::create_directories(base / "outside");
      std::ofstream(base / "project" / "sub" / "file.txt") << "x";
      root = fs::canonical(base / "project");
    }
    void TearDown() override { fs::remove_all(base); }

    fs::path base, root;
  };

  struct Case { const char *path; bool accepted; };
}

// One table for every caller: ProjectAssets, fonts, sprite preloads and the OBJ importer.
TEST_F(ProjectPath, AcceptsOnlyPathsThatStayInsideTheProject) {
  const Case cases[] = {
    {".", true},
    {"sub/file.txt", true},
    {"sub/missing.txt", true},
    {"sub/./file.txt", true},
    {"", false},
    {"..", false},
    {"sub/../../outside", false},
    {"/etc/passwd", false},
    {"C:/Windows", false},
    {"C:relative", false},
    {"sub\\file.txt", false},
    {"sub/\x01name", false},
  };
  for(const auto &test : cases) {
    fs::path resolved;
    std::string error;
    const bool accepted = sdk::resolve_project_path(root, test.path, resolved, error);
    EXPECT_EQ(accepted, test.accepted) << '"' << test.path << "\": " << error;
    if(accepted) EXPECT_TRUE(sdk::path_inside(root, resolved)) << test.path;
    else EXPECT_FALSE(error.empty()) << test.path;
  }
  fs::path resolved;
  std::string error;
  ASSERT_TRUE(sdk::resolve_project_path(root, ".", resolved, error));
  EXPECT_EQ(resolved, root);
}

TEST_F(ProjectPath, RefusesALinkThatLeavesTheProject) {
  std::error_code code;
  fs::create_directory_symlink(base / "outside", root / "escape", code);
  if(code) GTEST_SKIP() << "symlinks unavailable: " << code.message();
  fs::path resolved;
  std::string error;
  EXPECT_FALSE(sdk::resolve_project_path(root, "escape/file.txt", resolved, error));
}

TEST(PathInside, RejectsParentsAndSiblingsButAcceptsTheRoot) {
  const fs::path root = fs::temp_directory_path() / "project";
  EXPECT_TRUE(sdk::path_inside(root, root));
  EXPECT_TRUE(sdk::path_inside(root, root / "a" / "b"));
  EXPECT_FALSE(sdk::path_inside(root, root.parent_path()));
  EXPECT_FALSE(sdk::path_inside(root, root.parent_path() / "project-other"));
}
