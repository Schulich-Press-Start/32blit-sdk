// Runs the registry exporter (tools/blit-tools/export_registry.cpp) built with registry_export_actions.cpp and
// checks the actions and fallback names the editor's Input panel reads from registry.json.
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

TEST(RegistryExport, ListsDeclaredActionsWithFallbackButtonNamesInDeclarationOrder) {
  const auto output = std::filesystem::temp_directory_path() / "blit-registry-export-test.json";
  std::filesystem::remove(output);
  std::string command = "\"" BLIT_REGISTRY_EXPORTER "\" \"" + output.string() + "\"";
#ifdef _WIN32
  // cmd.exe strips one outer pair of quotes from a command that starts with one.
  command = '"' + command + '"';
#endif
  ASSERT_EQ(std::system(command.c_str()), 0);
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
