#include "editor_app.hpp"

#include <algorithm>
#include <functional>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
  }

  ScenePreview *Editor::file_target(bool &map) const {
    auto *scene = scene_context();
    if(!scene) return nullptr;
    switch(workspace_.edit_panel()) {
      case Workspace::LayersPanel: map = true; return scene;
      case Workspace::SceneViewportPanel: map = scene->map_only() || scene->paint_mode(); return scene;
      case Workspace::EntitiesPanel:
      case Workspace::PrefabsPanel: return scene->map_only() ? nullptr : scene;
      default: return nullptr;
    }
  }

  // Save, Undo, Redo and Revert for the scene or map that the viewport, Layers, Entities or Prefabs panel edits. A
  // viewport tab saves both of its files: the scene and the map it paints, whichever have unsaved edits.
  class Editor::SceneCommands final : public DocumentCommands {
  public:
    explicit SceneCommands(Editor &editor) : editor_(editor) {}
    bool available() const override {
      bool map = false;
      return editor_.file_target(map) != nullptr;
    }
    const char *kind() const override {
      bool map;
      target(map);
      return map ? "Map" : "Scene";
    }
    std::string path() const override {
      bool map;
      return target(map).file_path(map);
    }
    bool dirty() const override {
      bool map;
      const auto &scene = target(map);
      return saves_scene(scene) || scene.dirty(true);
    }
    void save_label(std::string &label, std::string &paths) const override {
      bool map;
      const auto &scene = target(map);
      const bool save_scene = saves_scene(scene), save_map = scene.dirty(true);
      if(save_scene && save_map) {
        const auto name = [](const std::string &path) { return fs::u8path(path).filename().u8string(); };
        paths = scene.file_path(false) + '\n' + scene.file_path(true);
        label = "Save Scene and Map (" + name(scene.file_path(false)) + ", " + name(scene.file_path(true)) + ')';
        return;
      }
      const bool map_file = !save_scene && (save_map || map);
      paths = scene.file_path(map_file);
      label = file_label(map_file ? "Save Map" : "Save Scene", paths);
    }
    const char *save_note() const override {
      bool map;
      return target(map).pending_drafts() ? "\nResolve unapplied inspector edits first." : "";
    }
    void save() override {
      bool map;
      auto &scene = target(map);
      const bool save_scene = saves_scene(scene), save_map = scene.dirty(true);
      if(save_scene) scene.save_file(editor_.project_, false);
      if(save_map) scene.save_file(editor_.project_, true);
    }
    bool can_history(bool redo) const override {
      bool map;
      return target(map).can_history(map, redo);
    }
    void history(bool redo) override {
      bool map;
      target(map).history(map, redo);
    }
    bool can_revert() const override {
      bool map;
      return target(map).dirty(map);
    }
    std::function<void()> revert() override {
      bool map;
      auto *scene = &target(map);
      return [scene, map, &project = editor_.project_] { scene->revert_file(project, map); };
    }
    const char *revert_note() const override {
      bool map;
      target(map);
      return map ? "This also affects other views of the same map." : nullptr;
    }
    bool unsaved() const override {
      return std::any_of(editor_.scenes_.begin(), editor_.scenes_.end(), [](const auto &scene) { return scene->dirty(); });
    }
    void save_all() override { save_views(false); }
    void save_problems(std::vector<SaveProblem> &problems) const override { list_problems(problems, false); }
    // A scene that cannot load would only fail in the game, so it stays unsaved and stops the start. Save keeps
    // accepting it: a half-finished scene is still work worth keeping.
    void save_to_run(std::vector<SaveProblem> &problems) override {
      save_views(true);
      list_problems(problems, true);
    }
#ifndef __EMSCRIPTEN__
    void unsaved_files(std::vector<UnsavedFile> &files) const override {
      each_file([&](const ScenePreview &view, bool map) { view.unsaved_file(map, files); });
    }
    bool restore_copy(const std::string &kind, const std::string &path, const SafetyContent &content) override {
      if(kind != "Scene" && kind != "Map") return false;
      const auto &scenes = editor_.scenes_;
      // A map can already be open below its scene.
      const auto shown = std::find_if(scenes.begin(), scenes.end(), [&](const auto &scene) { return kind == "Map" && scene->file_path(true) == path; });
      editor_.open_scene(shown == scenes.end() ? path : (*shown)->path());
      auto &view = *editor_.active_scene_;
      if(kind == "Map") view.restore_map(editor_.project_, content);
      else view.restore_scene(editor_.project_, content.files.at(0).bytes);
      return true;
    }
#endif

  private:
    // Calls visit(view, map) for each scene and map once, although several views can share one map.
    template<class Visit> void each_file(const Visit &visit) const {
      const auto &scenes = editor_.scenes_;
      for(auto it = scenes.begin(); it != scenes.end(); ++it) {
        visit(**it, false);
        if(std::none_of(scenes.begin(), it, [&](const auto &other) { return (*it)->other_map_view(*other); })) visit(**it, true);
      }
    }
    static std::string unfinished([[maybe_unused]] ScenePreview &view) {
#ifndef __EMSCRIPTEN__
      if(view.three_d() && view.dirty(false) && !view.pending_drafts()) return view.unfinished();
#endif
      return {};
    }
    void save_views(bool to_run) {
      each_file([&](ScenePreview &view, bool map) {
        if(map || !to_run || unfinished(view).empty()) view.save_file(editor_.project_, map);
      });
    }
    void list_problems(std::vector<SaveProblem> &problems, bool to_run) const {
      each_file([&](ScenePreview &view, bool map) {
        if(!view.dirty(map)) return;
        auto message = map || !to_run ? std::string() : unfinished(view);
        if(!message.empty()) message += "\nFinish it, remove it, or use File > Save Scene to run the scene as it is.";
        else message = view.save_problem(map);
        problems.push_back({view.file_path(map), std::move(message), [&editor = editor_, &view, map] {
          editor.open_scene(view.path());
          if(map) return;
          view.select_problem();
          editor.workspace_.show(Workspace::EntitiesPanel);
        }});
      });
    }
    // Only called while available(), so the edited panel has a scene.
    ScenePreview &target(bool &map) const {
      map = false;
      return *editor_.file_target(map);
    }
    static bool saves_scene(const ScenePreview &scene) { return !scene.map_only() && scene.dirty(false); }

    Editor &editor_;
  };

  // Save, Undo and Redo for the file selected in the Documents, UI, Audio, Input or VFX panel. Documents have no
  // Revert.
  class Editor::DocumentPanelCommands final : public DocumentCommands {
  public:
    explicit DocumentPanelCommands(Editor &editor) : editor_(editor) {}
    const char *kind() const override { return panel().second; }
    std::string path() const override { return editor_.documents_.active_path(panel().first); }
    bool dirty() const override { return editor_.documents_.active_dirty(panel().first); }
    void save() override { editor_.documents_.save_active(panel().first); }
    bool can_history(bool redo) const override { return editor_.documents_.can_history(panel().first, redo); }
    void history(bool redo) override { editor_.documents_.history(panel().first, redo); }
    bool revertible() const override { return false; }
    std::function<void()> revert() override { return {}; }
    bool unsaved() const override { return editor_.documents_.dirty(); }
    void save_all() override { editor_.documents_.save_all(); }
    void save_problems(std::vector<SaveProblem> &problems) const override {
      auto &documents = editor_.documents_;
      documents.each_unsaved([&](Documents::Panel panel, const std::string &path, const std::string &error) {
        problems.push_back({path, error, [&documents, panel, path] { documents.show_tab(panel, path); }});
      });
    }
#ifndef __EMSCRIPTEN__
    void unsaved_files(std::vector<UnsavedFile> &files) const override { editor_.documents_.unsaved_files(files); }
    bool restore_copy(const std::string &kind, const std::string &path, const SafetyContent &content) override {
      if(kind != "Document") return false;
      editor_.documents_.restore_copy(path, content.files.at(0).bytes);
      return true;
    }
#endif

  private:
    // The Documents panel and the kind of file the menus name, for the edited panel.
    std::pair<Documents::Panel, const char *> panel() const {
      switch(editor_.workspace_.edit_panel()) {
        case Workspace::UiPanel: return {Documents::UI, "UI Layout"};
        case Workspace::AudioPanel: return {Documents::Audio, "Audio Cues"};
        case Workspace::InputPanel: return {Documents::Input, "Input Bindings"};
        case Workspace::VfxPanel: return {Documents::Vfx, "Effect"};
        default: return {Documents::Text, "Document"};
      }
    }

    Editor &editor_;
  };

  void Editor::add_document_commands() {
    commands_.add({Workspace::DocumentPanel, Workspace::UiPanel, Workspace::AudioPanel, Workspace::InputPanel, Workspace::VfxPanel},
                  std::make_unique<DocumentPanelCommands>(*this));
    commands_.add({Workspace::SpritesPanel}, std::make_unique<TabbedAssetCommands<SpriteAssets>>(
      sprites_, "Sprite", [this] { workspace_.show(Workspace::SpritesPanel, true); }));
    commands_.add({Workspace::TilesetsPanel},
                  std::make_unique<TabbedAssetCommands<TilesetAssets>>(
                    tilesets_, "Tileset", [this] { workspace_.show(Workspace::TilesetsPanel, true); }, [this] { invalidate_maps(); }));
    commands_.add({Workspace::SceneViewportPanel, Workspace::LayersPanel, Workspace::EntitiesPanel, Workspace::PrefabsPanel},
                  std::make_unique<SceneCommands>(*this));
  }
}
