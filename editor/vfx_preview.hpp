#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct SDL_Renderer;

namespace editor {
  bool is_vfx_descriptor(std::string_view path);
  bool is_vfx_project_path(std::string_view path);
  void create_vfx_file(const std::filesystem::path &path);

  class VfxPreview {
  public:
    VfxPreview(SDL_Renderer *renderer, const std::filesystem::path &root);
    ~VfxPreview();
    VfxPreview(VfxPreview &&) noexcept;
    VfxPreview &operator=(VfxPreview &&) noexcept;

    // The desktop audition callback receives a project-relative WAV path.
    bool draw(std::string &source, const std::vector<std::string> &sprites, const std::vector<std::string> &audio,
              const std::function<std::string(const std::string &)> &play_audio,
              const std::function<void()> &new_sprite_layer);
    std::string add_sprite_layer(std::string &source, std::string_view sprite_path, std::string_view clip, unsigned cell);
    void invalidate();
    void finish_frame();
    bool playing() const;
    bool pending() const;
    bool can_history(bool redo) const;
    bool history(std::string &source,bool redo);

  private:
    struct State;
    std::unique_ptr<State> state_;
  };
}
