#include "editor_app.hpp"

#include <imgui.h>
#include <algorithm>
#include <system_error>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    // How often to look for the bridge of a game that is starting.
    constexpr Uint64 connect_interval_ms = 100;
  }

  // viewport_size: the editor session's 3D viewport resolution, 0x0 for Auto (see ThreeDPreviewContext).
  Editor::Editor([[maybe_unused]] const char *address, const char *project, SDL_Renderer *renderer,
                 [[maybe_unused]] sdk::RenderProfile3D viewport_size) : renderer_(renderer), project_(project),
    documents_(project_.root(), renderer), tilesets_(renderer, project_.root()), sprites_(renderer, project_.root()), maps_(project_.root())
#ifndef __EMSCRIPTEN__
    , three_d_(renderer)
#endif
    {
    add_document_commands();
#ifndef __EMSCRIPTEN__
    tiled_dialog_.width_em = 48.0f;
    tiled_dialog_.cancel = "Close";
    tiled_dialog_.close_on_create = false;
#endif
    if(project_.loaded()) documents_.set_registry(project_.registry());
    // A tilemap counts as 2D. Without any scene the project decides.
    documents_.set_scene_kind([this] {
      if(active_scene_) return active_scene_->three_d();
#ifndef __EMSCRIPTEN__
      return project_.scenes_3d() == Scenes3D::On;
#else
      return false;
#endif
    });
#ifndef __EMSCRIPTEN__
    three_d_.set_viewport_size(viewport_size);
    documents_.set_effect_view_3d([this](const EffectView3D &view) { return three_d_.draw_effect(project_, view); },
                                  [this](const std::string &path) { three_d_.forget_effect(path); });
    if(project_.loaded()) {
      file_watcher_ = std::make_unique<FileWatcher>(project_.root(), wake_editor);
      restore_layout();
      start_safety_copies();
    }
#else
    if(project_.loaded()) open_scene(project_.scene());
#endif
#ifndef __EMSCRIPTEN__
    if(address) {
      address_ = address;
      if(!project) connect();
    }
#endif
  }

  void Editor::invalidate_maps([[maybe_unused]] bool device_reset) {
    for(const auto &scene : scenes_) scene->invalidate_maps();
#ifndef __EMSCRIPTEN__
    three_d_.invalidate(device_reset);
#endif
  }

#ifndef __EMSCRIPTEN__
  bool Editor::tick() {
    bool changed = false;
    if(const auto files = project_files_changed.load(); files != files_seen_) {
      files_seen_ = files;
      // One frame shows it; a file that is written all the time must not add the settling frames each time.
      request_frame();
    }
    if(const auto listed = project_files_listed.load(); listed != files_listed_) {
      files_listed_ = listed;
      documents_.refresh_files(true);
      changed = true;
    }
    if(auto reply = client_.take_reply()) {
      // A failed attempt shows only as the end of "Connecting...", which the check below covers.
      changed |= reply->operation != Operation::Connect || reply->transport_error.empty();
      receive(*reply);
    }
    // After the reply, so the next queued command leaves at once: nothing else wakes an idle editor for it.
    auto &ragdolls = three_d_.running_ragdolls();
    ragdolls.set_game(has_world_, paused_);
    if(const auto *command = ragdolls.command()) submit({Operation::Ragdoll, *command});
    if(project_.active()) {
      const auto status = project_.status();
      const auto log = project_.log_revision();
      project_.tick();
      changed |= !project_.active() || status != project_.status();
      // Output arrives far faster than it can be read, so a stream of it draws at most 20 times a second.
      if(log != project_.log_revision() && log_frame_ == ImGui::GetFrameCount()) request_frame(log_drawn_ms_ + 50 - frame_clock_ms());
    }
    if(project_.take_failure()) {
      show_log();
      changed = true;
    }
    changed |= tick_light_bake();
    changed |= tiled_import_.tick();
    if(const auto scene=tiled_import_.take_scene()) {documents_.refresh_files();invalidate_maps();open_scene(*scene);}
    changed |= tick_safety_copies();
    persist_layout();
    if(project_.running() && !connected_ && !busy_ && auto_connect_ && SDL_GetTicks64() >= next_connect_) {
      next_connect_ = SDL_GetTicks64() + connect_interval_ms;
      connect();
    }
    // An automatic attempt that starts unseen stays unseen; one that follows another keeps "Connecting..." on screen.
    return changed || (busy_drawn_ && !busy_);
  }
#endif

  bool Editor::draw(Appearance &appearance) {
    maps_.finish_frame();
#ifndef __EMSCRIPTEN__
    layout_pending_ = true;
    busy_drawn_ = busy_;
    three_d_.finish_frame();
#endif

    const auto *viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->WorkPos);
    ImGui::SetNextWindowSize(viewport->WorkSize);
    // The host panel fills the OS window edge to edge: rounded corners would leave gaps at the window's corners.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::Begin("32blit editor", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                 ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_MenuBar);
    ImGui::PopStyleVar();
    const bool running = draw_header(appearance);
#ifndef __EMSCRIPTEN__
    if(has_world_ && !busy_ && ImGui::IsKeyPressed(ImGuiKey_F5, false))
      submit({Operation::Entities});
#endif
    workspace_.draw([this](Workspace::PanelId panel) { draw_panel(panel); });
    draw_project_settings_error();
#ifndef __EMSCRIPTEN__
    watch_scenes_3d();
    draw_scenes_3d_prompt();
    draw_project_rename();
    draw_import_tiled();
    draw_light_bake();
    draw_leave_prompt();
    draw_leftovers();
#endif
    documents_.draw_dialogs();
    route_file_request();
    ImGui::End();
    return running;
  }

  void Editor::draw_panel(PanelId index) {
#ifdef __EMSCRIPTEN__
    if(!project_.loaded()) {
      ImGui::TextDisabled("Create a new project or import a project ZIP.");
      return;
    }
#endif
    switch(index) {
      case Workspace::SceneViewportPanel: draw_scenes(); break;
#ifndef __EMSCRIPTEN__
      case Workspace::MeshesPanel: draw_meshes(); break;
#endif
      case Workspace::DocumentPanel: documents_.draw(Documents::Text); break;
      case Workspace::UiPanel: documents_.draw(Documents::UI); break;
      case Workspace::AudioPanel: documents_.draw(Documents::Audio); break;
      case Workspace::InputPanel: documents_.draw(Documents::Input); break;
      case Workspace::VfxPanel: documents_.draw(Documents::Vfx); break;
      case Workspace::ImagesPanel: documents_.draw(Documents::Images); break;
      case Workspace::FontsPanel: documents_.draw(Documents::Fonts); break;
      case Workspace::TilesetsPanel: {
        auto *scene = scene_context();
        if(scene) scene->prepare_map(project_);
        static const std::string no_tileset;
        TilesetAssets::MapBrush brush;
        if(scene) {
          const auto native=scene->selected_brush();
          brush.brush=native>0?native-scene->tileset_first_ref()+1:native;
          brush.select_stamp=[scene](const TileStamp &stamp) {scene->select_tileset_stamp(stamp);};
          brush.select_terrain=[scene](const sdk::TerrainSet &set,uint8_t color) {scene->select_tileset_terrain(set,color);};
          brush.refresh_terrain=[scene](const sdk::TerrainSet &set) {scene->select_tileset_terrain(set,0,true);};
        }
        tilesets_.draw(scene ? scene->tileset_path() : no_tileset, brush,
                       [this] { documents_.refresh_files(); invalidate_maps(); },
                       [this] { documents_.refresh_files(); return documents_.pngs(); });
        break;
      }
      case Workspace::SpritesPanel:
        sprites_.draw([this] { documents_.refresh_files(); return documents_.pngs(); },
                      [this] { documents_.refresh_files(); },
                      [this](const std::string &effect, const std::string &sprite, std::string_view clip, unsigned cell) {
                        return documents_.bind_vfx_layer(effect, sprite, clip, cell);
                      });
        break;
      case Workspace::EntitiesPanel:
      case Workspace::PrefabsPanel:
      case Workspace::LayersPanel:
        if(auto *scene = scene_context()) {
          ImGui::PushID(scene->path().c_str());
          if(index == Workspace::LayersPanel) scene->draw_layers(project_);
          else if(!scene->map_only()) scene->draw_objects(project_, index == Workspace::PrefabsPanel, documents_);
          else ImGui::TextDisabled("Open a scene to edit entities or prefabs.");
          ImGui::PopID();
          if(scene->take_reveal_request()) {
            workspace_.show(Workspace::SceneViewportPanel,true);
            active_scene_=scene;focus_scene_=true;
          }
        } else ImGui::TextDisabled("No scene open.");
        break;
#ifndef __EMSCRIPTEN__
      case Workspace::LivePanel: draw_live(); break;
      case Workspace::ToolsPanel: draw_tools(); break;
#endif
      case Workspace::FilesPanel:
        documents_.draw_files([this](const fs::path &file) {
          const auto matches = [&](std::string_view relative) {
            if(relative.empty()) return false;
            std::error_code error;
            return fs::equivalent(file, project_.root() / fs::u8path(relative), error);
          };
          if(matches("blit-project.json") || matches(project_.registry()) || matches(project_.scene())) return true;
          if(tilesets_.uses_file(matches) || sprites_.uses_file(matches)) return true;
#ifndef __EMSCRIPTEN__
          if(three_d_.depends_on(file)) return true;
#endif
          for(const auto &view : scenes_)
            if(view->depends_on(file) || matches(view->path()) || matches(view->file_path(true)) || matches(view->file_path(true) + ".json") ||
               matches(view->tileset_path())) return true;
          return false;
        });
        break;
      case Workspace::PanelCount: break;
    }
    // Map tool keys (B, R, G, E) reach the viewport's map while the viewport or the Tilesets panel is hovered or
    // was the last of these panels to take focus or a tab click, so picking a tile and pressing B just works.
    if(index == Workspace::SceneViewportPanel || index == Workspace::TilesetsPanel)
      if(auto *scene = scene_context(); scene && (workspace_.edit_panel() == index || ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)))
        scene->tool_shortcuts();
  }

  void Editor::open_scene(std::string path) {
    const auto existing = std::find_if(scenes_.begin(), scenes_.end(), [&](const auto &scene) { return scene->path() == path; });
    if(existing == scenes_.end()) {
#ifndef __EMSCRIPTEN__
      if(auto retained = retained_scene(path)) scenes_.push_back(std::move(retained));
      else scenes_.push_back(std::make_shared<ScenePreview>(std::move(path), renderer_, maps_, &three_d_));
#else
      scenes_.push_back(std::make_shared<ScenePreview>(std::move(path), renderer_, maps_));
#endif
      active_scene_ = scenes_.back().get();
    } else active_scene_ = existing->get();
    focus_scene_ = true;
    active_scene_->prepare_scene(project_);
    workspace_.show(Workspace::SceneViewportPanel);
  }

  void Editor::route_file_request() {
#ifndef __EMSCRIPTEN__
    if(documents_.take_file_scan()) three_d_.refresh_file_lists();
    if(documents_.take_3d_refresh()) three_d_.invalidate();
#endif
    if(const auto panel = documents_.take_panel_request()) {
      switch(*panel) {
        case Documents::Text: workspace_.show(Workspace::DocumentPanel, true); break;
        case Documents::UI: workspace_.show(Workspace::UiPanel, true); break;
        case Documents::Audio: workspace_.show(Workspace::AudioPanel, true); break;
        case Documents::Vfx: workspace_.show(Workspace::VfxPanel, true); break;
        case Documents::Images: workspace_.show(Workspace::ImagesPanel, true); break;
        case Documents::Fonts: workspace_.show(Workspace::FontsPanel, true); break;
        case Documents::Input: workspace_.show(Workspace::InputPanel, true); break;
        case Documents::PanelCount: break;
      }
    }
    if(auto effect = documents_.take_vfx_sprite_request(); !effect.empty()) {
      sprites_.request_vfx_sprite(std::move(effect));
      workspace_.show(Workspace::SpritesPanel, true);
    }
    auto path = documents_.take_asset_request();
    if(path.empty()) return;
    const auto ext = fs::u8path(path).extension();
    if(ext == ".scene" || ext == ".map") open_scene(std::move(path));
#ifndef __EMSCRIPTEN__
    else if(fs::u8path(path).stem().extension() == ".mesh") {
      if(std::find(mesh_tabs_.begin(), mesh_tabs_.end(), path) == mesh_tabs_.end()) mesh_tabs_.push_back(path);
      active_mesh_ = path;
      select_mesh_ = std::move(path);
      workspace_.show(Workspace::MeshesPanel, true);
    }
#endif
    else if(fs::u8path(path).stem().extension() == ".sprite") {
      sprites_.open(path);
      workspace_.show(Workspace::SpritesPanel);
    }
    else {
      tilesets_.open(path);
      workspace_.show(Workspace::TilesetsPanel);
    }
  }
}
