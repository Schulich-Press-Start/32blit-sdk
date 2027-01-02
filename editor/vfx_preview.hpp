#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

struct SDL_Renderer;

namespace editor {
  /// @brief Reports whether a name ends in ".vfx.json".
  /// @param path File name or path.
  /// @return True for a VFX descriptor name.
  bool is_vfx_descriptor(std::string_view path);
  /// @brief Reports whether a path is a valid project-relative VFX descriptor, as the runtime would accept it.
  /// @param path Project-relative path.
  /// @return True when the path is safe and ends in ".vfx.json".
  bool is_vfx_project_path(std::string_view path);

  /// @brief Visual editor and live preview for one .vfx.json document.
  ///
  /// The document text owned by the caller's tab is authoritative: draw() reparses it after source edits and writes
  /// each committed visual edit back into it.
  class VfxPreview {
  public:
    /// @param renderer Renderer for sprite textures.
    /// @param root Project root, for sprite and audio paths.
    VfxPreview(SDL_Renderer *renderer, const std::filesystem::path &root);
    ~VfxPreview();
    VfxPreview(VfxPreview &&) noexcept;
    VfxPreview &operator=(VfxPreview &&) noexcept;

    /// @brief Draws the editor and preview.
    /// @param source Document text; replaced when a visual edit commits.
    /// @param sprites Project sprite descriptors offered for sprite layers.
    /// @param audio Project audio cue files offered for cues.
    /// @param play_audio Auditions a project-relative WAV path; returns an error message or an empty string.
    /// @param new_sprite_layer Starts creating a new sprite for a layer.
    /// @return True when `source` changed.
    bool draw(std::string &source, const std::vector<std::string> &sprites, const std::vector<std::string> &audio,
              const std::function<std::string(const std::string &)> &play_audio,
              const std::function<void()> &new_sprite_layer);
    /// @brief Appends a sprite layer to the document, as one Undo step.
    /// @param source Document text, updated on success.
    /// @param sprite_path Project-relative saved .sprite.json.
    /// @param clip Clip name; empty to show a single cell.
    /// @param cell Atlas cell used when `clip` is empty.
    /// @return An error message, or an empty string on success.
    std::string add_sprite_layer(std::string &source, std::string_view sprite_path, std::string_view clip, unsigned cell);
    /// @brief Reparses the source on the next draw, after it was edited as text; stops playback.
    void invalidate();
    /// @brief Stops playback when the preview was not drawn this frame, so a hidden effect does not play on,
    /// with sound. Call once per frame after drawing.
    void finish_frame();
    /// @brief Reports whether the visual editor holds an edit not yet written to the source, or an error.
    /// @return True while saving or Undo would lose or skip that edit.
    bool pending() const;
    /// @brief Reports whether Undo or Redo is possible; never while an edit is pending.
    /// @param redo True to ask about Redo.
    /// @return True when history() would change the source.
    bool can_history(bool redo) const;
    /// @brief Replaces the source with the previous or next committed version.
    /// @param source Document text.
    /// @param redo True for Redo.
    /// @return True when the source changed.
    bool history(std::string &source,bool redo);
    /// @brief The source with the edit that is not written to it yet.
    /// @param note Receives what the effect does not accept; empty when the draft is valid.
    /// @return Document text. An invalid draft is kept as it is, so it can be corrected as text.
    std::string draft(std::string &note) const;
    /// @brief Replaces the source as one Undo step.
    /// @param source Document text.
    /// @param text New text, which need not be a valid effect.
    void replace(std::string &source,std::string text);

  private:
    struct State;
    std::unique_ptr<State> state_;
  };
}
