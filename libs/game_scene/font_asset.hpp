#pragma once

#include "graphics/font.hpp"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace sdk {
  class GameScene;

  /// Owns the bytes behind a runtime 32blit font.
  class FontAsset {
  public:
    FontAsset() = default;
    FontAsset(FontAsset &&) noexcept = default;
    FontAsset &operator=(FontAsset &&) noexcept = default;

    /// @brief Load a project-relative packed .font file. Call after GameScene::open().
    ///
    /// A failed load leaves the previous font unchanged, logs one error and keeps the reason in last_error().
    /// @param project_relative Path of the font inside the project, using '/'.
    /// @param game Open scene whose project supplies the font.
    /// @return True if the font loaded.
    bool load(std::string_view project_relative, const GameScene &game);
    /// @brief Reason for the most recent failed game-facing load().
    /// @return The message; empty after a successful load.
    const std::string &last_error() const { return last_error_; }

    /// @brief Tools and SDK use: load a packed FONT file at a trusted or already resolved path. Does not log.
    /// @param path Filesystem path of the font.
    /// @param error Receives the reason on failure, if not null.
    /// @return True if the font loaded; the previous font is kept otherwise.
    bool load(const std::filesystem::path &path, std::string *error = nullptr);
    /// @brief Tools and SDK use: resolve an authored .font path inside a project directory, then load it.
    /// @param root Project directory.
    /// @param relative Project-relative .font path using '/'.
    /// @param error Receives the reason on failure, if not null.
    /// @return True if the font loaded; the previous font is kept otherwise.
    bool load_project(const std::filesystem::path &root, std::string_view relative, std::string *error = nullptr);

    /// Get a borrowed view, or minimal_font if empty. Keep this asset alive and unchanged
    /// while the view is in use.
    blit::Font font() const;

  private:
    std::vector<uint8_t> bytes_;
    std::string last_error_;
  };
}
