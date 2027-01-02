#pragma once

#ifndef __EMSCRIPTEN__
#include "bridge_client.hpp"
#include "file_watcher.hpp"
#include "ragdoll_inspector.hpp"
#include "three_d_preview.hpp"
#include "light_bake.hpp"
#include "safety_copies.hpp"
#include "tiled_import.hpp"
#endif
#include "appearance.hpp"
#include "asset_path_ui.hpp"
#include "collision_categories_dialog.hpp"
#include "document_commands.hpp"
#include "documents.hpp"
#include "frame_pacing.hpp"
#include "project.hpp"
#include "scene_preview.hpp"
#include "sprite_assets.hpp"
#include "tileset_assets.hpp"
#include "workspace.hpp"

#include <SDL.h>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <imgui.h>
#include <nlohmann/json.hpp>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace editor {
#ifdef _WIN32
  /// @brief A project to create, as File > New Project asks for it.
  struct NewProject {
    /// The new project folder.
    std::filesystem::path folder;
    /// True for a 3D game, false for a 2D game.
    bool three_d = false;
  };
#endif

  /// @brief The editor window's contents: the open project, its documents and panels, and the connection to a
  /// running game. main.cpp owns the window and the frame loop; the member functions are split by area across
  /// the editor_*.cpp files.
  class Editor {
  public:
    /// @brief Opens a project, or starts without one.
    /// @param address Bridge address of a running game to attach to, or null. Desktop only.
    /// @param project Project folder, or null for none.
    /// @param renderer Renderer for textures.
    /// @param viewport_size The session's 3D viewport resolution, 0x0 for Auto (see ThreeDPreviewContext).
    Editor(const char *address, const char *project, SDL_Renderer *renderer, sdk::RenderProfile3D viewport_size = {});
#ifndef __EMSCRIPTEN__
    /// @brief The layout saved in the project's .editor-layout.json: panels and open tabs.
    /// @return The layout document.
    nlohmann::json layout_json() const;
    /// @brief Reopens the saved layout. Keeps the default layout when the file is missing or invalid, and then shows the
    /// startup scene.
    void restore_layout();
    /// @brief Saves the layout when it changed; checks at most once a second, and only after a frame was drawn.
    void persist_layout();
#endif

    /// @brief A running Input panel capture takes the next key or controller button before ImGui sees it.
    /// @param event SDL event.
    /// @return True when the capture took it.
    bool capture_input(const SDL_Event &event) { return documents_.capture_event(event); }

    /// @brief Reports unsaved edits in any document.
    /// @return True when Save All has work.
    bool has_unsaved_files() const { return commands_.unsaved(); }

#ifdef __EMSCRIPTEN__
    /// @brief The open project's folder.
    /// @return Folder in the browser file system; empty without a project.
    const std::filesystem::path &project_root() const { return project_.root(); }
#else
    /// @brief Asks before the editor closes or opens another project. Without unsaved files it does not ask.
    ///
    /// take_leave() then reports when the editor may go.
    void request_leave();
    /// @brief Reports whether the question is open.
    /// @return True until the user answered.
    bool asking_to_leave() const { return leave_ == Leave::Ask; }
    /// @brief Takes, once, the permission to close: nothing was unsaved, or the user saved or gave up the edits.
    /// @return True when the editor may close now.
    bool take_leave();
    /// @brief Reports whether a process or import needs its output read. Bridge replies wake the loop themselves.
    /// @return True while the frame loop must poll.
    bool needs_poll() const { return project_.active() || tiled_import_.active() || light_bake_.active(); }
#endif
#ifdef _WIN32
    /// @brief Takes, once, a File > Open Project request.
    /// @return True when the user asked to open a project.
    bool take_open_project_request() { return std::exchange(open_project_requested_, false); }
    /// @brief Takes, once, a File > New Project request.
    /// @return The new project to create.
    std::optional<NewProject> take_new_project_request() { return std::exchange(new_project_request_, std::nullopt); }
#endif

    /// @brief Reloads every scene view's map and the 3D previews on next use, after files or the renderer changed.
    /// @param device_reset True when the renderer lost its textures.
    void invalidate_maps(bool device_reset = false);

#ifndef __EMSCRIPTEN__
    /// @brief Reads bridge replies, project processes and Tiled imports, and reconnects a launched game.
    /// @return True when something on screen changed, so the loop must draw.
    bool tick();
    /// @brief Time the 3D previews spent in the last frame.
    /// @return Raster and upload times.
    ThreeDFrameTiming frame_timing() const noexcept { return three_d_.frame_timing(); }
    /// @brief The session's 3D viewport resolution.
    /// @return 0x0 for Auto.
    sdk::RenderProfile3D viewport_size() const noexcept { return three_d_.viewport_size(); }
#endif

    /// @brief Draws the menu bar, the panels and the dialogs for one frame.
    /// @param appearance UI appearance, for the View menu.
    /// @return False when the user chose File > Exit.
    bool draw(Appearance &appearance);

  private:
    friend struct EditorTestAccess;
    using PanelId = Workspace::PanelId;

    ScenePreview *scene_context() const {
      return workspace_.is_open(Workspace::SceneViewportPanel) ? active_scene_ : nullptr;
    }

#ifndef __EMSCRIPTEN__
    struct EntityRow {
      int index;
      std::string name, label;
      std::vector<std::string> components;
    };

    struct Field {
      std::string name, type, value, draft;

      bool editable() const {
        return type == "bool" || type == "int32" || type == "uint32" || type == "float" ||
               type == "string" || type == "path";
      }
    };
#endif

    // Panels and file routing (editor_app.cpp).
    void draw_panel(PanelId index);
    void open_scene(std::string path);
    void route_file_request();

    // Commands for Save, Revert, Undo and Redo (editor_commands.cpp).
    void add_document_commands();
    ScenePreview *file_target(bool &map) const;
    class SceneCommands;
    class DocumentPanelCommands;
    void save_all_files() { commands_.save_all(); }

    // Scene, tilemap and mesh tabs and the new viewport file dialog (editor_scene_tabs.cpp).
    bool loses_map(const ScenePreview &view) const;
    void create_viewport_asset(const std::filesystem::path &dest);
    void request_viewport_asset();
    void draw_new_asset(bool add);
    void draw_scenes();
#ifndef __EMSCRIPTEN__
    void draw_meshes();
#endif

    // Menu bar, shortcuts and their dialogs (editor_menus.cpp).
    bool draw_header(Appearance &appearance);

    // The startup scene and whether the game has 3D scenes (editor_project_settings.cpp).
    void change_project(const std::function<void()> &change);
    void draw_startup_scene_menu();
    void draw_scene_tab_menu(const ScenePreview &scene);
    void draw_project_settings_error();
#ifndef __EMSCRIPTEN__
    void draw_scenes_3d_item();
    void watch_scenes_3d();
    bool ask_for_3d(Project::Launch mode);
    void draw_scenes_3d_prompt();
#endif

#ifndef __EMSCRIPTEN__
    // Project-wide key rename and its history (editor_project_rename.cpp).
    struct RenameView {
      std::shared_ptr<ScenePreview> view;
      std::shared_ptr<ScenePreview::RenameState> parked;
      std::pair<uint64_t, uint64_t> boundary;
    };
    struct ProjectRename {
      std::shared_ptr<ScenePreview> owner;
      SceneRenameTarget target;
      std::string replacement;
      std::vector<SceneRenameFile> files;
      std::vector<RenameView> views;
    };
    std::vector<std::shared_ptr<ScenePreview>> retained_scenes() const;
    std::shared_ptr<ScenePreview> retained_scene(const std::string &path) const;
    bool rename_affects(const ScenePreview &view, const std::vector<SceneRenameFile> &files) const;
    bool can_project_history(bool redo) const;
    void apply_project_rename();
    void project_rename_history(bool redo);
    void draw_project_rename();

    // Import Tiled map dialog (editor_project_dialogs.cpp).
    void draw_import_tiled();

    // Bake Light window (editor_light_bake.cpp).
    void prepare_host_tools();
    bool tick_light_bake();
    void start_light_bake(bool dry_run);
    void draw_light_bake();

    // Launching and attaching to the game, the Live and Tools panels and the console (editor_game.cpp).
    void draw_live();
    void draw_tools();
    void show_log();
    void draw_attach_dialog(bool show_attach);
    const std::string &preview_scene_path() const;
    void start_game(Project::Launch mode);
    // Saves every edit, then runs start. When a file cannot be saved, nothing starts and a dialog lists it.
    void save_then_run(const char *command, const std::function<void()> &start);
    void draw_save_problems();
    // Draws each file with its problem and a Show button. Returns true when a file was shown.
    static bool draw_problem_list(const std::vector<SaveProblem> &problems);
    // The question before closing with unsaved files (editor_leave.cpp).
    void draw_leave_prompt();

    // Copies of unsaved work, and what a crashed editor left (editor_safety_copies.cpp).
    void start_safety_copies();
    // Returns true when the window must show something new.
    bool tick_safety_copies();
    void restore_leftover(const SafetyCopies::Leftover &copy);
    void draw_safety_menu();
    void draw_safety_status();
    void draw_leftovers();
    void submit(Request request);
    void connect() { connect(address_); }
    void connect(const std::string &address);
    void clear_selection();
    void disconnected();
    void get_component();
    void update_entities(const nlohmann::json &list);
    void update_fields(const nlohmann::json &values);
    void receive(Reply &reply);
    void select_entity(int index);
    void draw_entity_picker();
    void apply_field(const EntityRow &row, const Field &field);
    void draw_component_fields(const EntityRow &row);
    void draw_console();
#endif

    SDL_Renderer *renderer_;
    Project project_;
    Documents documents_;
    TilesetAssets tilesets_;
    SpriteAssets sprites_;
    MapDocuments maps_;
#ifndef __EMSCRIPTEN__
    ThreeDPreviewContext three_d_;
    TiledImport tiled_import_;
    bool show_tiled_import_=false;
    // SDK and Python that run its host tools, filled by prepare_host_tools() when a dialog that needs them opens.
    std::string host_sdk_,host_python_="python";
    LightBake light_bake_;
    struct {
      LightBakePlan plan;
      LightBakeOptions options;
      // Chosen entries of plan.meshes and plan.lights.
      std::vector<char> meshes, lights;
      std::optional<LightBake::Result> result;
      bool estimate_due = false, baking = false;
    } bake_dialog_;
    std::string tiled_rasterizer_;
    bool tiled_fonts_=false;
    NewFileDialog tiled_dialog_{"Import Tiled map", "maps", "level", ".tmj", "Convert and open native scene",
                                NewFileDialog::Target::ExistingFile};
    std::vector<std::string> mesh_tabs_;
    std::string active_mesh_, mesh_notice_;
    // One-shot tab selection for a newly opened or restored mesh. Setting SetSelected every frame would undo the
    // user's tab clicks.
    std::string select_mesh_;
#endif
    std::vector<std::shared_ptr<ScenePreview>> scenes_;
#ifndef __EMSCRIPTEN__
    std::vector<ProjectRename> rename_undo_, rename_redo_;
    std::shared_ptr<ScenePreview> rename_owner_;
    SceneRenameTarget rename_target_;
    std::string rename_replacement_, rename_error_, rename_history_error_;
#endif
    std::string render_settings_error_, project_settings_error_;
#ifndef __EMSCRIPTEN__
    // The "Use 3D in this project?" question. It asks at the first 3D component, and again before a start.
    struct {
      bool open = false;
      // The start that waits for the answer.
      std::optional<Project::Launch> start;
      // Answers that hold until the project is opened again.
      bool declined = false, run_without = false;
      // The scene and its state when it was last looked at, so that only an edit asks.
      const ScenePreview *view = nullptr;
      std::pair<uint64_t, uint64_t> state;
    } scenes_3d_prompt_;
    // The files that stopped the last start, and the command that wanted to start.
    std::vector<SaveProblem> save_problems_;
    const char *stopped_command_ = "";
    enum class Leave { No, Ask, Now } leave_ = Leave::No;
    // Save All and Close could not save every file.
    bool leave_failed_ = false;
    // Null when this user has no folder for them.
    std::unique_ptr<SafetyCopies> safety_copies_;
    // Seconds between copies; 0 for none.
    int safety_interval_ = 60;
    double safety_checked_ = 0;
    struct LeftoverRow {
      SafetyCopies::Leftover copy;
      // Why restoring it failed.
      std::string error;
    };
    std::vector<LeftoverRow> leftovers_;
    bool show_leftovers_ = false, discard_leftovers_ = false;
#endif
    CollisionCategoriesDialog collision_categories_dialog_;
    int render_fps_draft_ = 60;
    bool motion_interpolation_draft_ = false;
    ScenePreview *active_scene_ = nullptr, *pending_close_ = nullptr;
    DocumentCommandTable<Workspace::PanelCount> commands_{std::make_unique<NoDocumentCommands>("Scene")};
    std::function<void()> revert_;
    std::string revert_path_;
    const char *revert_note_ = nullptr;
    std::string close_error_;
    int new_viewport_kind_=-1;
    bool focus_scene_ = false;
    bool new_map_ = false;
    bool new_scene_3d_ = false;
    int new_cells_[2] = {32, 24};
    std::string new_tileset_;
    NewFileDialog new_viewport_{"Create viewport file", "scenes", "level", ".scene"};
    std::vector<std::string> new_tilesets_;
    Workspace workspace_;
    ImGuiKey frame_key_ = ImGuiKey_F, pan_key_ = ImGuiMod_Shift;
#ifndef __EMSCRIPTEN__
    Uint64 layout_checked_ = 0;
    // A frame was drawn since the last check, so the layout may have changed.
    bool layout_pending_ = false;
    std::string layout_saved_;
    std::unique_ptr<FileWatcher> file_watcher_;
    // project_files_changed at the last tick().
    uint64_t files_seen_ = 0;
    // project_files_listed at the last tick().
    uint64_t files_listed_ = project_files_listed.load();
#endif
#ifdef _WIN32
    bool open_project_requested_ = false;
    NewFileDialog new_project_{"New Project", "", "my-game", "", "Create", NewFileDialog::Target::NewFolder};
    std::optional<NewProject> new_project_request_;
    // 1 for 3D, 0 for 2D, -1 until the user chose.
    int new_project_3d_ = -1;
#endif
#ifndef __EMSCRIPTEN__
    int tool_ = 0;
    bool auto_connect_ = false;
    Uint64 next_connect_ = 0;
    // busy_ when the last frame was drawn.
    bool busy_drawn_ = false;
    BridgeClient client_{wake_editor};
    // Last frame that drew the build log and its time, so new output redraws only while the log shows.
    int log_frame_ = -1;
    double log_drawn_ms_ = 0;
    bool busy_ = false, connected_ = false, has_world_ = false, loaded_ = false, paused_ = false;
    std::string address_ = "127.0.0.1:8765";
    std::string attach_address_;
    std::string title_, feedback_, command_, sent_command_, component_, applied_path_;
    std::optional<std::string> renamed_to_;
    std::vector<EntityRow> entities_;
    nlohmann::json schemas_;
    int selected_ = -1;
    std::vector<Field> fields_;
#endif
  };

#ifdef _WIN32
  /// @brief Checks a new project name, which becomes the project folder and CMake project name.
  /// @param name Project name.
  /// @throws std::runtime_error When the name is empty, too long or has characters other than letters, digits, spaces,
  ///   hyphens and underscores.
  void check_project_name(const std::string &name);
  /// @brief The user's Documents folder.
  /// @return The folder; empty when Windows does not report one.
  std::filesystem::path documents_folder();
  /// @brief Shows the Windows folder picker.
  /// @param owner Window that owns the picker.
  /// @param creating True to choose where a new project goes, false to open an existing project.
  /// @return The chosen folder; empty when the user cancelled.
  /// @throws std::runtime_error When the picker fails.
  std::filesystem::path pick_project_folder(HWND owner, bool creating);
  /// @brief Creates a project folder from the scene starter. A 3D project starts with a floor, a camera and a light.
  /// @param parent Folder to create the project in.
  /// @param name Project name; see check_project_name().
  /// @param editor_dir Folder of the editor executable, which holds a packaged SceneStarter.
  /// @param sdk_dir SDK checkout, whose templates/scene-game is used without a packaged starter.
  /// @param three_d True for a 3D game.
  /// @return The new project folder.
  /// @throws std::runtime_error When the name is invalid, the starter is missing or the folder exists.
  std::filesystem::path create_native_project(const std::filesystem::path &parent, const std::string &name,
                                             const std::filesystem::path &editor_dir, const std::filesystem::path &sdk_dir,
                                             bool three_d);
#endif
}
