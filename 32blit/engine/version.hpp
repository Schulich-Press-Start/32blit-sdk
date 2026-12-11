#pragma once

namespace blit {
  /// @brief The SDK version the game was built with.
  /// @return A version string such as "v0.3.2", fixed at build time.
  const char *get_version_string();
  /// @brief When the SDK library was built.
  /// @return A date string fixed at build time.
  const char *get_build_date();

  /// @brief The game's own metadata, as set by blit_metadata() in its CMake file. Fields the game did not set are null.
  struct GameMetadata {
    /// @brief Game title.
    const char *title = nullptr;
    /// @brief Author name.
    const char *author = nullptr;
    /// @brief Short description.
    const char *description = nullptr;
    /// @brief Game version text.
    const char *version = nullptr;
    /// @brief Project web page.
    const char *url = nullptr;
    /// @brief Launcher category, for example "game" or "demo".
    const char *category = nullptr;
  };

  /// @brief Read the running game's metadata.
  /// @return A copy of the metadata; strings point into the game's read-only data.
  GameMetadata get_metadata();
}
