// Runs the registry exporter (tools/blit-tools/export_registry.cpp) built with registry_export_actions.cpp and
// checks the actions and fallback names the editor's Input panel reads from registry.json.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace {
  int run(std::string command) {
#ifdef _WIN32
    // cmd.exe strips one outer pair of quotes from a command that starts with one.
    command = '"' + command + '"';
#endif
    return std::system(command.c_str());
  }
}

// A build without 3D must not take away components that the project's scenes use.
TEST(RegistryExport, AGameWithout3DKeepsThe3DComponentsItsRegistryLists) {
  const auto folder = std::filesystem::temp_directory_path();
  const auto output = folder / "blit-registry-export-2d.json", previous = folder / "blit-registry-export-previous.json";
  const auto exported = [&](const char *before) {
    std::ofstream(previous) << before;
    EXPECT_EQ(run("\"" BLIT_REGISTRY_EXPORTER_2D "\" \"" + output.string() + "\" \"" + previous.string() + "\""), 0);
    std::ifstream input(output);
    return nlohmann::json::parse(input);
  };
  const auto kept = exported(R"({"version": 1, "components": {"Camera3D": {"fov": "float"}, "Removed": {}}})");
  EXPECT_TRUE(kept.at("components").contains("Camera3D") && kept.at("components").contains("Sprite"));
  EXPECT_EQ(kept.at("defaults").at("Camera3D").at("fov"), "60");
  EXPECT_FALSE(kept.at("components").contains("Light3D") || kept.at("components").contains("Removed"));
  const auto plain = exported("{}");
  EXPECT_FALSE(plain.at("components").contains("Camera3D") || plain.at("choices").contains("Light3D"));
  std::filesystem::remove(output);
  std::filesystem::remove(previous);
}

TEST(RegistryExport, ListsDeclaredActionsWithFallbackButtonNamesInDeclarationOrder) {
  const auto output = std::filesystem::temp_directory_path() / "blit-registry-export-test.json";
  std::filesystem::remove(output);
  ASSERT_EQ(run("\"" BLIT_REGISTRY_EXPORTER "\" \"" + output.string() + "\""), 0);
  std::ifstream input(output);
  const auto registry = nlohmann::json::parse(input);
  input.close();
  std::filesystem::remove(output);

  ASSERT_TRUE(registry.at("components").contains("Name"));
  const auto expected = nlohmann::json::parse(R"([
    {"name": "move_left", "fallback": "DPAD_LEFT"}, {"name": "jump", "fallback": "A"},
    {"name": "pause", "fallback": "MENU"}, {"name": "photo", "fallback": null}])");
  // Tables register in static-initialisation order, which the linker chooses; each table keeps its own order.
  const auto &actions = registry.at("actions");
  ASSERT_EQ(actions.size(), expected.size());
  const bool movement_first = actions[0] == expected[0];
  for(std::size_t i = 0; i < expected.size(); ++i) EXPECT_EQ(actions[i], expected[(i + (movement_first ? 0 : 2)) % 4]);
}
