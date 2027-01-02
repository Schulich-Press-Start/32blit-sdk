#pragma once

#include "asset_path_ui.hpp"
#include "preview_image.hpp"
#include "safety_copy.hpp"
#include "sprite_clips.hpp"
#include "frame_timing_controls.hpp"
#include "numeric_field.hpp"
#include "split_pane.hpp"

#include <array>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  /// @brief The Sprites panel: one tab per open .sprite.json, editing its atlas grid and animation clips.
  class SpriteAssets {
  public:
    /// @param renderer Renderer for atlas textures.
    /// @param root Project root.
    SpriteAssets(SDL_Renderer *renderer, const std::filesystem::path &root);
    /// @brief Opens a sprite in a tab and selects it, or selects its existing tab. Errors show in the panel.
    /// @param path Project-relative .sprite.json, or a PNG whose descriptor sits beside it.
    void open(const std::string &path);
    /// @brief Paths of every open tab, for the saved layout.
    /// @return Project-relative paths, sorted.
    std::vector<std::string> open_paths() const {
      std::vector<std::string> paths;
      for(const auto &entry : tabs_) paths.push_back(entry.first);
      return paths;
    }
    /// @brief Starts choosing a sprite for a new VFX sprite layer; the next draw offers the create-sprite dialog.
    /// @param effect_path Project-relative .vfx.json that receives the layer.
    void request_vfx_sprite(std::string effect_path);
    /// @brief Adds a sprite layer to an effect: (effect, sprite, clip, cell). An empty clip binds the single cell.
    /// Returns an error message, or an empty string on success.
    using BindVfx = std::function<std::string(const std::string &effect, const std::string &sprite,
                                              std::string_view clip, unsigned cell)>;
    /// @brief Draws the panel.
    /// @param list_pngs Lists project PNGs for the create dialog.
    /// @param refresh_files Called after the panel creates project files, so the file list rescans.
    /// @param bind_vfx Binds a saved clip or cell to the effect from request_vfx_sprite().
    void draw(const std::function<std::vector<std::string>()> &list_pngs,
              const std::function<void()> &refresh_files, const BindVfx &bind_vfx);
    /// @brief Path of the selected tab.
    /// @return Project-relative path; empty when no tab is open.
    const std::string &active_path() const { return active_tab_; }
    /// @brief Reports whether the selected tab has unsaved edits.
    /// @return True when Save would write the active tab.
    bool active_dirty() const;
    /// @brief Reports whether any tab has unsaved edits, including committed-but-unsaved frame durations.
    /// @return True when Save All would write something.
    bool dirty() const;
    /// @brief Visits every tab with unsaved edits.
    /// @param visit Called with the project-relative path and the tab's last error.
    void each_unsaved(const std::function<void(const std::string &, const std::string &)> &visit) const {
      for(const auto &[path, tab] : tabs_) if(tab.dirty || tab.timing_pending()) visit(path, tab.error);
    }
    /// @brief Reports whether an open tab is, or draws its atlas from, a file, so the file is not deleted under it.
    /// @param matches Tests one project-relative path.
    /// @return True when any descriptor or atlas image matches.
    bool uses_file(const std::function<bool(std::string_view)> &matches) const {
      for(const auto &[path, tab] : tabs_)
        if(matches(path) || matches(tab.descriptor.image)) return true;
      return false;
    }
    /// @brief Reports whether the selected tab can undo or redo.
    /// @param redo True to ask about Redo.
    /// @return True when history() would change something.
    bool can_history(bool redo) const;
    /// @brief Undoes or redoes one step in the selected tab.
    /// @param redo True for Redo.
    void history(bool redo);
    /// @brief Saves edited tabs. Errors show in each tab.
    /// @param all True for every tab, false for the selected tab only.
    void save(bool all);
    /// @brief Reloads a tab from disk, dropping its unsaved edits.
    /// @param path Project-relative path of an open tab; unknown paths are ignored.
    void revert(const std::string &path);
#ifndef __EMSCRIPTEN__
    /// @brief Lists every tab with unsaved edits, for the safety copies. A typed frame duration is only noted.
    /// @param kind UnsavedFile::kind of the entries.
    /// @param files Receives one entry per tab.
    void unsaved_files(const std::string &kind, std::vector<UnsavedFile> &files) const;
    /// @brief Opens a sprite with a safety copy as one Undo step, or a new draft when it was never saved.
    /// @param path Project-relative .sprite.json.
    /// @param bytes The copied descriptor.
    /// @throws std::exception When the sprite cannot be opened or the copy is not a sprite.
    void restore_copy(const std::string &path, const std::string &bytes);
#endif

  private:
    friend struct EditorTestAccess;
    struct Revision {
      sdk::SpriteClips descriptor;
      std::string clip;
      size_t frame;
      uint64_t id;
    };
    struct Tab {
      sdk::SpriteClips descriptor;
      std::optional<std::string> original;
      PreviewImage preview;
      std::string error, clip, vfx_path;
      std::array<char, 128> clip_name{};
      int width = 8, height = 8;
      unsigned cell = 0;
      /// Atlas zoom step; 0 fits the panel.
      int atlas_zoom = 0;
      size_t frame = 0;
      uint64_t started = 0, elapsed = 0;
      std::vector<Revision> undo, redo;
      uint64_t revision = 0, saved_revision = 0, next_revision = 0;
      /// Changes with every edit of any tab, for the safety copies.
      uint64_t edits = 0;
      SplitState split{.48f, .48f};
      ImGuiID duration_id = 0;
      bool timing_pending() const {return numeric_pending(duration_id);}
      bool loaded = false, dirty = false, playing = false;
    };

    void load(const std::string &path, Tab &tab);
    bool save_tab(const std::string &path, Tab &tab);
    void draw_vfx_binding(const std::string &path, Tab &tab, const BindVfx &bind_vfx);
    void suggest_draft(std::string image);
    void create(const std::filesystem::path &file, const std::string &relative);
    void draw_tab(Tab &tab, const std::function<std::vector<std::string>()> &list_pngs);
    void draw_atlas(Tab &tab);
    void draw_clip(Tab &tab);
    static void record_edit(Tab &tab);
    static void changed(Tab &tab);

    SDL_Renderer *renderer_;
    std::filesystem::path root_;
    std::map<std::string, Tab> tabs_;
    std::string active_tab_, pending_tab_, closing_tab_, error_, new_image_;
    NewFileDialog new_sprite_{"New sprite descriptor", "assets/sprite", "sprite", ".sprite.json", "Create draft"};
    std::string vfx_request_, new_vfx_path_;
    std::vector<std::string> pngs_;
    bool new_external_ = false;
    bool refresh_pending_ = false;
  };
}
