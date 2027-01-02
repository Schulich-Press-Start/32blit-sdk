#pragma once

#include <SDL.h>

#include <filesystem>
#include <memory>

namespace editor {
  /// @brief The folder of the editor's own files for this user: preferences and safety copies.
  /// @return The folder that BLIT_EDITOR_USER_DIR names, otherwise SDL's preference folder; empty when there is none.
  inline std::filesystem::path user_folder() {
    if(const auto *chosen = SDL_getenv("BLIT_EDITOR_USER_DIR"); chosen && *chosen) return std::filesystem::u8path(chosen);
    const std::unique_ptr<char, decltype(&SDL_free)> folder(SDL_GetPrefPath("32blit", "Editor"), SDL_free);
    return folder ? std::filesystem::u8path(folder.get()) : std::filesystem::path();
  }
}
