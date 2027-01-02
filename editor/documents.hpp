#pragma once
#include "asset_path_ui.hpp"
#include "font_workspace.hpp"
#include "input_panel.hpp"
#include "preview_image.hpp"
#include "safety_copy.hpp"
#include "text_history.hpp"
#include "ui_preview.hpp"
#include "vfx_preview.hpp"
#include "vfx3d_preview.hpp"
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
#ifndef __EMSCRIPTEN__
#include "../libs/game_scene/scene_3d_assets.hpp"
#endif

namespace sdk { class ProjectAssets; struct ModelImportResult; }
namespace editor {
  struct SceneRenameFile;
#ifndef __EMSCRIPTEN__
  /// @brief Formats model import diagnostics as `file:line: message` lines.
  /// @param result Result of a model import or reimport.
  /// @return One line per diagnostic, or an empty string.
  std::string import_diagnostics(const sdk::ModelImportResult &result);
#endif
  /// @brief The file-based document panels (text, UI layouts, audio cues, VFX, images, fonts, input bindings and, on
  /// desktop, materials) and the Project Files tree.
  ///
  /// Each panel shows tabs of open files. Requests that another panel must handle (open a scene, map, sprite, mesh or
  /// tileset) are queued and taken by the editor once per frame with the take_*() calls.
  class Documents {
  public:
    /// @param root Project root; empty for no project.
    /// @param renderer Renderer for image and font textures.
    Documents(const std::filesystem::path &root, SDL_Renderer *renderer);
    ~Documents();
    Documents(const Documents &) = delete;
    Documents &operator=(const Documents &) = delete;
    /// @brief The panels this class draws. PanelCount is the number of panels, not a panel.
    enum Panel { Text, UI, Audio, Vfx, Images, Fonts, Input, PanelCount };
    /// @brief Draws one panel's tabs and the selected document.
    /// @param panel Panel to draw.
    void draw(Panel panel);
    /// @brief Draws the modal dialogs (close prompts, new-file and import dialogs). Call once per frame after the
    /// panels, even when none is visible.
    void draw_dialogs();
    /// @brief Reports whether any tab has unsaved edits.
    /// @return True when Save All would write something.
    bool dirty() const;
    /// @brief Reports whether a panel's selected tab has unsaved edits.
    /// @param panel Panel to check.
    /// @return True when save_active() would write something.
    bool active_dirty(Panel panel) const;
    /// @brief The project-relative path of a panel's selected tab, which save_active() and history() act on.
    /// @param panel Panel to check.
    /// @return The path, or an empty string when the panel has no tab.
    const std::string &active_path(Panel panel) const { return panels_[panel].active; }
    /// @brief Saves a panel's selected tab. Errors show in the tab.
    /// @param panel Panel whose tab to save.
    void save_active(Panel panel);
    /// @brief Saves every edited tab. Errors show in each tab.
    void save_all();
    /// @brief Visits every tab with unsaved edits.
    /// @param visit Called with the panel, the project-relative path and the tab's last save error.
    void each_unsaved(const std::function<void(Panel, const std::string &, const std::string &)> &visit) const {
      for(const auto &tab : tabs_) if(tab.unsaved()) visit(tab.panel, tab.path, tab.save_error);
    }
    /// @brief Selects an open tab and asks for its panel, in the view the user left it in.
    /// @param panel Panel of the tab.
    /// @param path Project-relative path.
    void show_tab(Panel panel, const std::string &path) {
      panels_[panel].active = path;
      panels_[panel].select = true;
      panel_request_ = panel;
    }
    /// @brief Reports whether a panel's selected tab can undo or redo.
    /// @param panel Panel to check.
    /// @param redo True to ask about Redo.
    /// @return True when history() would change something.
    bool can_history(Panel panel,bool redo) const;
    /// @brief Undoes or redoes one step in a panel's selected tab.
    /// @param panel Panel to change.
    /// @param redo True for Redo.
    void history(Panel panel,bool redo);
    /// @brief Reloads a saved text tab after a project setting rewrote its file; never discards dirty work.
    ///
    /// A tab with unsaved edits keeps them and shows a warning instead.
    /// @param path Project-relative path.
    void reload_saved_file(const std::string &path);
    /// @brief Shows the Open File dialog on the next draw_dialogs().
    void request_open() { open_requested_ = true; }
    /// @brief Shows the New VFX dialog.
    /// @param three_d Kind to preselect; without it, the kind of scene the user works in.
    void request_new_vfx(std::optional<bool> three_d = {});
    /// @brief Tells what kind of scene the user works in, for new effects.
    /// @param is_3d Returns true for 3D.
    void set_scene_kind(std::function<bool()> is_3d) { scene_is_3d_ = std::move(is_3d); }
    /// @brief Connects the 3D view of effect tabs. Without it they show a hint instead.
    /// @param draw Draws an effect.
    /// @param close Called with the path of an effect whose tab closed.
    void set_effect_view_3d(DrawEffect3D draw, std::function<void(const std::string &)> close) {
      draw_effect_3d_ = std::move(draw);
      close_effect_3d_ = std::move(close);
    }
    /// @brief Shows the New Audio Cue File dialog.
    void request_new_audio() { new_audio_.request(root_); }
    /// @brief Shows the New UI Layout dialog.
    void request_new_ui_layout() { new_ui_.request(root_); }
    /// @brief Shows the New Input Bindings dialog.
    void request_new_input_bindings() { new_input_.request(root_); }
    /// @brief Sets the registry.json the Input panel reads declared actions and fallbacks from.
    /// @param registry Project-relative path, as Project::registry() returns it.
    void set_registry(const std::string &registry) { registry_ = root_ / std::filesystem::u8path(registry); }
    /// @brief Offers an SDL event to a running Input panel capture before ImGui sees it.
    /// @param event Event from the editor's event loop.
    /// @return True when a capture used the event.
    bool capture_event(const SDL_Event &event);
    /// @brief Shows the Import Bitmap Font dialog.
    void request_import_font() { font_import_requested_ = true; }
    /// @brief Opens a project file in the panel for its type, or queues it for another panel (see take_asset_request()).
    /// @param path Project-relative path.
    /// @param source True to open an asset descriptor as text instead of in its visual editor.
    /// @return False, with the error shown in the panel, for a file that cannot be opened.
    bool open(const std::string &path, bool source = false);
    /// @brief Takes the panel that should be shown and focused, once.
    /// @return The panel, or nothing.
    std::optional<Panel> take_panel_request();
    /// @brief Draws the Project Files tree with copy, paste and delete.
    /// @param is_asset_open Returns true for any absolute path that must not be deleted while an asset is open.
    void draw_files(const std::function<bool(const std::filesystem::path &)> &is_asset_open);
    /// @brief Takes a file another panel must open (scene, map, sprite, mesh or tileset), once.
    /// @return Project-relative path, or an empty string.
    std::string take_asset_request();
    /// @brief Takes a VFX effect that asked for a new sprite layer, once; the Sprites panel handles it.
    /// @return Project-relative .vfx.json, or an empty string.
    std::string take_vfx_sprite_request();
    /// @brief Adds a sprite layer to an open effect tab and selects it, as SpriteAssets::BindVfx.
    /// @param effect Project-relative .vfx.json of an open tab.
    /// @param sprite Project-relative saved .sprite.json.
    /// @param clip Clip name; empty to show a single cell.
    /// @param cell Atlas cell used when `clip` is empty.
    /// @return An error message, or an empty string on success.
    std::string bind_vfx_layer(const std::string &effect, const std::string &sprite, std::string_view clip, unsigned cell);
    /// @brief Rescans the project folder for the file tree and the asset lists below. Open documents and their edits are kept.
    /// @param keep_message Keep the panel's last message, for a rescan the user did not ask for.
    void refresh_files(bool keep_message = false);
    /// @brief Like refresh_files(), and the 3D views also read the files they use again.
    void reload_files();
    /// @brief Project tilesets from the last scan.
    /// @return Project-relative .tileset.json paths.
    std::vector<std::string> tilesets() const;
    /// @brief Project PNGs from the last scan.
    /// @return Project-relative .png paths.
    std::vector<std::string> pngs() const;
    /// @brief Paths of every open tab, for the saved layout.
    /// @return Project-relative paths in tab order.
    std::vector<std::string> open_paths() const {
      std::vector<std::string> paths;
      for(const auto &tab : tabs_) paths.push_back(tab.path);
      return paths;
    }
    /// @brief The selected tab of each panel, for the saved layout.
    /// @return Project-relative paths.
    std::vector<std::string> active_paths() const {
      std::vector<std::string> paths;
      for(const auto &panel : panels_) if(!panel.active.empty()) paths.push_back(panel.active);
      return paths;
    }
    /// @brief Sprite descriptors from the last scan, without the ".sprite.json" suffix.
    /// @return Project-relative stems.
    const std::vector<std::string> &sprite_stems() const { return sprite_stems_; }
    /// @brief Scenes from the last scan.
    /// @return Project-relative .scene paths.
    const std::vector<std::string> &scene_paths() const { return scene_paths_; }
    /// @brief Project files of some types from the last scan, for asset pickers.
    /// @param suffixes File name endings, such as ".mesh.json".
    /// @return Project-relative paths in name order.
    std::vector<std::string> files_ending(const std::vector<std::string_view> &suffixes) const;
#ifndef __EMSCRIPTEN__
    /// @brief Lists every tab with unsaved edits, including an effect draft that was not accepted, for the safety copies.
    /// @param files Receives one entry per tab.
    void unsaved_files(std::vector<UnsavedFile> &files) const;
    /// @brief Opens a file and replaces its text with a safety copy, as one Undo step.
    /// @param path Project-relative path.
    /// @param bytes The copy, as it would be saved.
    /// @throws std::runtime_error When the file cannot be opened or the copy is not text.
    void restore_copy(const std::string &path, std::string_view bytes);
    /// @brief Checks that open text tabs can follow a scene rename.
    /// @param files A rename from prepare_scene_rename().
    /// @param undo True when the rename is being undone.
    /// @throws std::runtime_error When an affected tab has unsaved edits or would exceed the text editor's limits.
    void check_scene_rename(const std::vector<SceneRenameFile> &files, bool undo = false) const;
    /// @brief Updates open text tabs to the bytes a published scene rename wrote.
    /// @param files A rename from prepare_scene_rename().
    /// @param undo True when the rename was undone.
    /// @throws std::runtime_error As check_scene_rename(), before any tab changes.
    void apply_scene_rename(const std::vector<SceneRenameFile> &files, bool undo = false);
    /// @brief Shows the Import Model dialog (OBJ, glTF, GLB or FBX).
    void request_import_model() { model_import_requested_ = true; }
    /// @brief Shows the New Material dialog.
    void request_new_material() { new_material_.request(root_); }
    /// @brief Takes, once, whether the 3D previews must read their files again.
    /// @return True after a mesh or material was saved, or after reload_files().
    bool take_3d_refresh() { return std::exchange(three_d_refresh_, false); }
    /// @brief Takes, once, whether the project folder was scanned again, so lists built elsewhere follow.
    /// @return True after refresh_files().
    bool take_file_scan() { return std::exchange(files_scanned_, false); }
#endif
  private:
    friend struct EditorTestAccess;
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
      sdk::MaterialReflection3D reflection;
      bool needs_parse = true, valid = false;
      void parse(const std::string &source);
    };
#endif
    struct Tab {
      std::string path, label;
      PreviewImage image;
      std::string content, original, save_error;
      // Undo for every kind of document except effects and input bindings, whose editors keep their own.
      TextHistory history;
      bool history_pending = false;
      std::string_view line_ending = "\n";
      std::optional<UiPreview> ui;
      std::optional<AudioEditor> audio;
      std::unique_ptr<EffectEditor> vfx;
      std::optional<FontPreview> font;
      std::optional<InputBindingsEditor> input;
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
      // Changes with every edit of any tab.
      uint64_t revision = 0;
      void index_lines();
      void update_cursor(int offset);
      void load_text();
      void content_changed();
      bool own_history() const { return vfx || input; }
      bool unsaved() const { return modified || (vfx && vfx->pending()); }
    };
    bool save(Tab &tab);
    void draw_document(Tab &tab);
    void draw_text(Tab &tab);
    void draw_audio(Tab &tab);
    void draw_vfx(Tab &tab);
    void draw_image(Tab &tab);
    void suggest_new_vfx();
    bool draw_new_vfx_choices();
    void draw_new_vfx();
    void draw_new_audio();
    void draw_new_ui_layout();
    void draw_new_input();
    void draw_import_font();
#ifndef __EMSCRIPTEN__
    void draw_material(Tab &tab);
    void draw_import_model();
    void draw_new_material();
    bool model_import_requested_ = false, three_d_refresh_ = false, files_scanned_ = false;
    std::string model_source_;
    // Import scale and sdk::ModelImportAxis values for up (+Y) and forward (+Z); the defaults change nothing.
    double model_scale_ = 1;
    int model_up_ = 2, model_forward_ = 4;
    NewFileDialog new_mesh_{"Import Model", "assets/mesh", "model", ".mesh.json", "Import"};
    NewFileDialog new_material_{"New Material", "assets/material", "new", ".material.json"};
    std::vector<std::string> model_paths_, image_paths_;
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
    std::vector<std::string> audio_paths_;
    std::vector<Tab> tabs_;
    struct PanelState { std::string active; bool select = false; };
    std::array<PanelState, PanelCount> panels_;
    std::optional<Panel> panel_request_;
    std::string pending_close_, path_, error_, browser_error_, scan_error_;
    std::string asset_request_, vfx_sprite_request_;
    enum class FileAction { None, Paste, ConfirmDelete };
    FileAction file_action_ = FileAction::None;
    std::string copied_path_, operation_path_;
    bool delete_directory_ = false;
    bool open_requested_ = false;
    NewFileDialog new_vfx_{"New VFX", "assets/vfx", "effect", ".vfx.json"};
    bool new_vfx_3d_ = false;
    size_t new_vfx_start_ = 0;
    // The 2D effect to start from instead, its scale, and the name suggested last.
    std::string new_vfx_source_, new_vfx_suggested_;
    float new_vfx_pixels_ = 32;
    std::function<bool()> scene_is_3d_;
    DrawEffect3D draw_effect_3d_;
    std::function<void(const std::string &)> close_effect_3d_;
    NewFileDialog new_audio_{"New Audio Cue File", "assets/audio", "cues", ".audio.json"};
    NewFileDialog new_ui_{"New UI Layout", "assets/ui", "menu", ".ui.json"};
    NewFileDialog new_input_{"New Input Bindings", "assets", "input", ".bindings"};
    std::filesystem::path registry_;
    NewFileDialog new_font_{"Import Bitmap Font", "assets/font", "font", ".font", "Import"};
    bool font_import_requested_ = false;
    struct FontImportDraft {
      FontSheet sheet;
      std::vector<std::string> pngs;
      std::string source, source_error;
    } font_import_;
  };
}
