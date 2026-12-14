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
    void save_all() override {
      auto &scenes = editor_.scenes_;
      for(auto it = scenes.begin(); it != scenes.end(); ++it) {
        auto &view = **it;
        view.save_file(editor_.project_, false);
        if(view.dirty(true) && std::none_of(scenes.begin(), it, [&](const auto &other) { return view.other_map_view(*other); }))
          view.save_file(editor_.project_, true);
      }
    }

  private:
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
    commands_.add({Workspace::SpritesPanel}, std::make_unique<TabbedAssetCommands<SpriteAssets>>(sprites_, "Sprite"));
    commands_.add({Workspace::TilesetsPanel},
                  std::make_unique<TabbedAssetCommands<TilesetAssets>>(tilesets_, "Tileset", [this] { invalidate_maps(); }));
    commands_.add({Workspace::SceneViewportPanel, Workspace::LayersPanel, Workspace::EntitiesPanel, Workspace::PrefabsPanel},
                  std::make_unique<SceneCommands>(*this));
  }
}
