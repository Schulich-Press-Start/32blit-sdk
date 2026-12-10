#pragma once
#include "asset_path_ui.hpp"
#include "font_workspace.hpp"
#include "preview_image.hpp"
#include "ui_preview.hpp"
#include "vfx_preview.hpp"
#include <array>
#include <filesystem>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <memory>
#include <vector>
#include <nlohmann/json.hpp>

namespace sdk { class ProjectAssets; struct ObjImportResult; }
namespace editor {
  struct SceneRenameFile;
#ifndef __EMSCRIPTEN__
  /// @brief Formats OBJ import diagnostics as `file:line: message` lines.
  /// @param result Result of an OBJ import or reimport.
  /// @return One line per diagnostic, or an empty string.
  std::string import_diagnostics(const sdk::ObjImportResult &result);
#endif
  class Documents {
  public:
    Documents(const std::filesystem::path &root, SDL_Renderer *renderer);
    ~Documents();
    Documents(const Documents &) = delete;
    Documents &operator=(const Documents &) = delete;
    enum Panel { Text, UI, Audio, Vfx, Images, Fonts, PanelCount };
    void draw(Panel panel);
    void draw_dialogs();
    bool dirty() const;
    bool vfx_playing() const;
    bool active_dirty(Panel panel) const;
    void save_active(Panel panel);
    void save_all();
    bool can_history(Panel panel,bool redo) const;
    void history(Panel panel,bool redo);
    // Refresh a saved text tab after a project setting commits; never discard dirty work.
    void reload_saved_file(const std::string &path);
    void request_open() { open_requested_ = true; }
    void request_new_vfx() { new_vfx_.request(root_); }
    void request_new_audio() { new_audio_.request(root_); }
    void request_new_ui_layout() { new_ui_.request(root_); }
    void request_import_font() { font_import_requested_ = true; }
    bool open(const std::string &path, bool source = false);
    std::optional<Panel> take_panel_request();
    // Return true for any absolute path that must not be deleted while an asset is open.
    void draw_files(const std::function<bool(const std::filesystem::path &)> &is_asset_open);
    std::string take_asset_request();
    std::string take_vfx_sprite_request();
    std::string bind_vfx_layer(const std::string &effect, const std::string &sprite, std::string_view clip, unsigned cell);
    void refresh_files();
    std::vector<std::string> tilesets() const;
    std::vector<std::string> pngs() const;
    std::vector<std::string> open_paths() const {
      std::vector<std::string> paths;
      for(const auto &tab : tabs_) paths.push_back(tab.path);
      return paths;
    }
    const std::vector<std::string> &sprite_stems() const { return sprite_stems_; }
    const std::vector<std::string> &scene_paths() const { return scene_paths_; }
    const std::vector<std::string> &effect_paths() const {return effect_paths_;}
#ifndef __EMSCRIPTEN__
    void check_scene_rename(const std::vector<SceneRenameFile> &files, bool undo = false) const;
    void apply_scene_rename(const std::vector<SceneRenameFile> &files, bool undo = false);
    void request_import_obj() { obj_import_requested_ = true; }
    void request_new_material() { new_material_.request(root_); }
    bool take_3d_refresh() { return std::exchange(three_d_refresh_, false); }
#endif
  private:
    struct AudioEditor {
      std::vector<std::pair<std::string, std::string>> cues;
      std::size_t selected = std::string::npos;
      std::string id, wav, parse_error, playback_error;
      bool needs_parse = true;

      void parse(const std::string &source);
      void select(std::size_t index);
      void write(std::string &source) const;
    };
#ifndef __EMSCRIPTEN__
    struct MaterialEditor {
      nlohmann::json descriptor;
      float color[3] = {1, 1, 1};
      std::string texture, error;
      bool needs_parse = true, changed = false, valid = false;
      void parse(const std::string &source);
    };
#endif
    struct Tab {
      std::string path, label;
      PreviewImage image;
      std::string content, original, save_error;
      std::string_view line_ending = "\n";
      std::optional<UiPreview> ui;
      std::optional<AudioEditor> audio;
      std::optional<VfxPreview> vfx;
      std::optional<FontPreview> font;
#ifndef __EMSCRIPTEN__
      std::optional<MaterialEditor> material;
#endif
      std::vector<int> line_starts;
      int cursor = 0, line = 1, column = 1;
      bool bom = false, modified = false, open = true;
      bool show_source = false;
      bool reload_text = false;
      float image_zoom = 1.0f, image_fit_scale = 1.0f;
      bool image_fit = true;

      Panel panel = Text;
      void index_lines();
      void update_cursor(int offset);
      void load_text();
      void content_changed();
      bool unsaved() const { return modified || (vfx && vfx->pending()); }
    };
    bool save(Tab &tab);
    void draw_document(Tab &tab);
    void draw_text(Tab &tab);
    void draw_audio(Tab &tab);
    void draw_vfx(Tab &tab);
    void draw_image(Tab &tab);
    void draw_new_vfx();
    void draw_new_audio();
    void draw_new_ui_layout();
    void draw_import_font();
#ifndef __EMSCRIPTEN__
    void draw_material(Tab &tab);
    void draw_import_obj();
    void draw_new_material();
    bool obj_import_requested_ = false, three_d_refresh_ = false;
    std::string obj_source_;
    NewFileDialog new_mesh_{"Import Static OBJ", "assets/mesh", "model", ".mesh.json", "Import"};
    NewFileDialog new_material_{"New Material", "assets/material", "new", ".material.json"};
    std::vector<std::string> obj_paths_, image_paths_;
    std::shared_ptr<sdk::ProjectAssets> material_assets_;
#endif
#ifndef __EMSCRIPTEN__
    std::string play_audio(const std::string &tab_path, const std::string &wav);
    void stop_audio();

    SDL_AudioDeviceID audio_device_ = 0;
    bool audio_initialized_ = false;
    std::string playing_tab_;
#endif
    void draw_close_prompt();
    void erase_closed_tabs();
    void draw_file_tree(std::size_t first, std::size_t last, std::size_t offset);
    void draw_file_actions(std::string_view path, bool directory);
    void draw_file_operation(const std::function<bool(const std::filesystem::path &)> &is_asset_open);
    void paste_file();
    void delete_file(const std::function<bool(const std::filesystem::path &)> &is_asset_open);
    std::filesystem::path root_;
    SDL_Renderer *renderer_;
    struct ProjectFile { std::string path; bool previewable; };
    std::vector<ProjectFile> files_;
    std::vector<std::string> sprite_stems_, scene_paths_, wav_paths_, font_paths_;
    std::vector<std::string> audio_paths_,effect_paths_;
    std::vector<Tab> tabs_;
    struct PanelState { std::string active; bool select = false; };
    std::array<PanelState, PanelCount> panels_;
    std::optional<Panel> panel_request_;
    std::string pending_close_, path_, error_, browser_error_;
    std::string asset_request_, vfx_sprite_request_;
    enum class FileAction { None, Paste, ConfirmDelete };
    FileAction file_action_ = FileAction::None;
    std::string copied_path_, operation_path_;
    bool delete_directory_ = false;
    bool open_requested_ = false;
    NewFileDialog new_vfx_{"New VFX", "assets/vfx", "effect", ".vfx.json"};
    NewFileDialog new_audio_{"New Audio Cue File", "assets/audio", "cues", ".audio.json"};
    NewFileDialog new_ui_{"New UI Layout", "assets/ui", "menu", ".ui.json"};
    NewFileDialog new_font_{"Import Bitmap Font", "assets/font", "font", ".font", "Import"};
    bool font_import_requested_ = false;
    struct FontImportDraft {
      FontSheet sheet;
      std::vector<std::string> pngs;
      std::string source, source_error;
    } font_import_;
  };
}
