// The game-facing load(project_relative, GameScene) overloads of the UI asset classes.
// They live in BlitGameScene, not BlitUiScreen, so tools can link the UI classes
// without GameScene.
#include "font_asset.hpp"
#include "game_scene.hpp"
#include "project_assets.hpp"
#include "ui_screen.hpp"
#include "world_ui_panel.hpp"

#include <exception>
#include <string>

namespace sdk {
  namespace {
    // Prefixes `reason` with the asset path and logs it once.
    bool report(std::string &last_error, std::string_view project_relative, const std::string &reason) {
      last_error.assign(project_relative.data(), project_relative.size());
      last_error += ": ";
      last_error += reason;
      blit::log(blit::LogLevel::Error, "%s", last_error.c_str());
      return false;
    }
  }

  bool UiScreen::load(std::string_view project_relative, const GameScene &game) {
    const auto assets = game.project_assets();
    if(!assets) return report(last_error_, project_relative, "No project is open.");
    try {
      if(load(*assets->json(project_relative), assets->root())) return true;
    } catch(const std::exception &exception) {
      last_error_ = exception.what();
    }
    return report(last_error_, project_relative, std::string(last_error_));
  }

  bool WorldUiPanel::load(std::string_view project_relative, const GameScene &game) {
    const auto assets = game.project_assets();
    if(!assets) return report(last_error_, project_relative, "No project is open.");
    if(load(*assets, project_relative)) return true;
    return report(last_error_, project_relative, std::string(last_error_));
  }

  bool FontAsset::load(std::string_view project_relative, const GameScene &game) {
    const auto assets = game.project_assets();
    if(!assets) return report(last_error_, project_relative, "No project is open.");
    if(load_project(assets->root(), project_relative, &last_error_)) return true;
    return report(last_error_, project_relative, std::string(last_error_));
  }
}
