#include "editor_app.hpp"
#include "numeric_field.hpp"
#include "project_file_publication.hpp"
#include "tabs.hpp"
#include "toolbar.hpp"
#ifndef __EMSCRIPTEN__
#include "../libs/game_scene/model_import.hpp"
#endif

#include <imgui.h>
#include <algorithm>
#include <stdexcept>
#include <system_error>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
    using Json = nlohmann::json;
  }

  bool Editor::loses_map(const ScenePreview &view) const {
    return view.dirty(true) && std::none_of(scenes_.begin(), scenes_.end(), [&](const auto &other) {
      return other.get() != &view && view.other_map_view(*other);
    });
  }

  void Editor::create_viewport_asset(const fs::path &dest) {
    if(new_map_) {
      if(new_cells_[0] < 1 || new_cells_[0] > 1024 || new_cells_[1] < 1 || new_cells_[1] > 1024)
        throw std::runtime_error("Map dimensions must be between 1 and 1024 cells.");
      if(new_tileset_.empty()) throw std::runtime_error("Import and select a tileset first.");
      blit::Map map({0, 0, new_cells_[0], new_cells_[1]});
      const auto cells = static_cast<size_t>(new_cells_[0]) * new_cells_[1];
      map.add_layer("Ground",std::vector<blit::TileRef>(cells));
      const auto bytes = blit::write_map(map);
      if(bytes.empty()) throw std::runtime_error("Cannot serialize the new tilemap.");
      auto metadata = dest;
      metadata += ".json";
      const auto json = Json{{"tileset", new_tileset_}}.dump(2) + '\n';
      write_new_file(metadata, json.data(), json.size());
      try { write_new_file(dest, bytes.data(), bytes.size()); }
      catch(...) {
        std::error_code error;
        fs::remove(metadata, error);
        throw;
      }
    } else {
      const std::string_view scene = new_scene_3d_
        ? "scene 1 Untitled\nentity camera\n  Transform3D z=6\n  Camera3D\n"
        : "scene 1 Untitled\n";
      write_new_file(dest, scene.data(), scene.size());
    }
    documents_.refresh_files();
    invalidate_maps();
    open_scene(dest.lexically_relative(project_.root()).generic_u8string());
#ifndef __EMSCRIPTEN__
    if(!new_map_ && new_scene_3d_ && !scenes_3d_prompt_.declined && project_.scenes_3d() == Scenes3D::Off) scenes_3d_prompt_.open = true;
#endif
  }

  void Editor::request_viewport_asset() {
    new_tileset_.clear();
    new_viewport_.suffix = new_map_ ? ".map" : ".scene";
    new_viewport_.request(project_.root());
    if(!new_map_) return;
    documents_.refresh_files();
    new_tilesets_ = documents_.tilesets();
    if(new_tilesets_.size() == 1) new_tileset_ = new_tilesets_.front();
    // A map also reserves its .map.json sidecar name, and sits beside the scene being edited.
    const auto sidecar_exists = [&](const fs::path &candidate) {
      auto sidecar = project_.root() / candidate;
      sidecar += ".json";
      std::error_code error;
      const auto status = fs::symlink_status(sidecar, error);
      if(error == std::errc::no_such_file_or_directory) return false;
      if(error) throw std::system_error(error, "Cannot inspect map metadata path");
      return status.type() != fs::file_type::not_found;
    };
    const bool sibling = active_scene_ && !active_scene_->map_only();
    const auto scene = sibling ? fs::u8path(active_scene_->path()) : fs::path("scenes/level");
    try {
      new_viewport_.path = project_file_input_name(suggested_project_file_path(project_.root(), scene.parent_path(),
        scene.stem().u8string(), ".map", sidecar_exists), ".map");
    } catch(const std::exception &error) { new_viewport_.error = error.what(); }
  }

  void Editor::draw_new_asset(bool add) {
    bool create = new_viewport_kind_>=0;
    if(create) {new_map_=new_viewport_kind_==2;new_scene_3d_=new_viewport_kind_==1;new_viewport_kind_=-1;}
    if(add) ImGui::OpenPopup("New viewport file");
    if(ImGui::BeginPopup("New viewport file")) {
      if(ImGui::MenuItem("New 2D Scene")) { new_map_ = new_scene_3d_ = false; create = true; }
#ifndef __EMSCRIPTEN__
      if(ImGui::MenuItem("New 3D Scene")) { new_map_ = false; new_scene_3d_ = true; create = true; }
#endif
      if(ImGui::MenuItem("New Tilemap")) { new_map_ = true; new_scene_3d_ = false; create = true; }
      ImGui::EndPopup();
    }
    if(create) request_viewport_asset();
    const auto inputs = [&] {
      ImGui::SeparatorText(new_map_ ? "New Tilemap" : new_scene_3d_ ? "New 3D Scene" : "New 2D Scene");
      if(!new_map_) return true;
      ImGui::TextUnformatted("Width / Height (cells)");
      numeric_pair<int>("##New cells width","##New cells height",sdk::FieldType::Int32,new_cells_,1.0f,1);
      if(ImGui::BeginCombo("Tileset", new_tileset_.empty() ? "Choose a tileset" : new_tileset_.c_str())) {
        for(const auto &path : new_tilesets_)
          if(ImGui::Selectable(path.c_str(), new_tileset_ == path)) new_tileset_ = path;
        ImGui::EndCombo();
      }
      if(new_tilesets_.empty()) ImGui::TextDisabled("Use Tilesets > + to import an atlas first.");
      return !new_tileset_.empty();
    };
    new_viewport_.draw(project_.root(), inputs, [&](const fs::path &dest, const std::string &) { create_viewport_asset(dest); });
  }

  void Editor::draw_scenes() {
    if(!active_scene_ && !scenes_.empty()) {active_scene_=scenes_.front().get();focus_scene_=true;}
    ScenePreview *closed = nullptr;
    bool add = false;
    if(ImGui::BeginTabBar("viewport files", ImGuiTabBarFlags_FittingPolicyResizeDown)) {
      // With one scene there is nothing to tell apart.
      const bool mark_startup = documents_.scene_paths().size() > 1;
      for(const auto &scene : scenes_) {
        ImGuiTabItemFlags flags = scene->dirty() ? ImGuiTabItemFlags_UnsavedDocument : ImGuiTabItemFlags_None;
        if(focus_scene_ && scene.get() == active_scene_) flags |= ImGuiTabItemFlags_SetSelected;
        bool open = true;
        const auto &path = scene->path();
        const auto label = (mark_startup && path == project_.scene() ? path + " (startup)###" : path + "###") + path;
        const bool selected = begin_tab(label.c_str(), &open, flags);
        draw_scene_tab_menu(*scene);
        if(selected) {
          if(!focus_scene_ || scene.get() == active_scene_) {
            active_scene_ = scene.get();
            focus_scene_ = false;
          }
          ImGui::EndTabItem();
        }
        if(!open) {
          if(scene->dirty(false) || loses_map(*scene)) {
            pending_close_ = scene.get();close_error_.clear();
          } else closed = scene.get();
        }
      }
      if(project_.loaded()) {
        add = trailing_add_tab_button("Create a scene or tilemap");
      }
      ImGui::EndTabBar();
    }
    draw_new_asset(add);
    if(pending_close_) {
      if(!ImGui::IsPopupOpen("Close unsaved file?")) ImGui::OpenPopup("Close unsaved file?");
      if(ImGui::BeginPopupModal("Close unsaved file?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextWrapped("Closing %s would lose:",pending_close_->path().c_str());
        if(pending_close_->dirty(false)) ImGui::BulletText("Scene: %s",pending_close_->file_path(false).c_str());
        if(loses_map(*pending_close_)) {
          if(pending_close_->native_map_dirty()) ImGui::BulletText("Map: %s",pending_close_->file_path(true).c_str());
          if(pending_close_->map_sidecar_dirty()) ImGui::BulletText("Map sidecar: %s.json",pending_close_->file_path(true).c_str());
        }
        if(pending_close_->pending_drafts()) ImGui::BulletText("%zu unapplied inspector edits",pending_close_->pending_drafts());
        if(ImGui::Button(pending_close_->pending_drafts()?"Apply, Save and Close":"Save and Close")) {
          const bool scene_ready=pending_close_->apply_drafts();
          if(scene_ready) {
            pending_close_->save_file(project_,false);
            if(loses_map(*pending_close_)) pending_close_->save_file(project_,true);
            if(!pending_close_->dirty(false) && !loses_map(*pending_close_)) {closed=std::exchange(pending_close_,nullptr);ImGui::CloseCurrentPopup();}
            else close_error_=pending_close_->save_problem(pending_close_->dirty(true));
          } else close_error_=pending_close_->save_problem(scene_ready);
        }
        if(ImGui::Button("Discard and Close")) {
          closed = std::exchange(pending_close_, nullptr);
          closed->discard_drafts();
          if(closed->dirty(false)) closed->revert_file(project_, false);
          if(loses_map(*closed)) closed->revert_file(project_, true);
          ImGui::CloseCurrentPopup();
        }
        if(ImGui::Button("Cancel")) {pending_close_=nullptr;ImGui::CloseCurrentPopup();}
        if(!close_error_.empty()) ImGui::TextWrapped("%s",close_error_.c_str());
        ImGui::EndPopup();
      }
    }
    if(closed) {
      if(closed == active_scene_) active_scene_ = nullptr;
      scenes_.erase(std::find_if(scenes_.begin(), scenes_.end(), [=](const auto &scene) { return scene.get() == closed; }));
      if(!active_scene_ && !scenes_.empty()) active_scene_=scenes_.front().get();
      focus_scene_ = true;
    }
    if(active_scene_) {
      ImGui::PushID(active_scene_->path().c_str());
      active_scene_->draw_viewport(project_, frame_key_, pan_key_, documents_);
      ImGui::PopID();
    } else ImGui::TextDisabled("Open a scene or tilemap from Project Files, or use + above to create one.");
  }

#ifndef __EMSCRIPTEN__
  void Editor::draw_meshes() {
    if(compact_button("Import Model...")) documents_.request_import_model();
    if(mesh_tabs_.empty()) { ImGui::TextDisabled("Import a model or open a .mesh.json from Project Files."); return; }
    std::string close;
    if(ImGui::BeginTabBar("mesh files", ImGuiTabBarFlags_FittingPolicyResizeDown)) {
      for(const auto &path : mesh_tabs_) {
        bool open = true;
        const auto flags = path == select_mesh_ ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
        if(begin_tab(path.c_str(), &open, flags)) { active_mesh_ = path; ImGui::EndTabItem(); }
        if(!open) close = path;
      }
      ImGui::EndTabBar();
      select_mesh_.clear();
    }
    if(!close.empty()) {
      three_d_.forget_mesh(close);
      mesh_tabs_.erase(std::remove(mesh_tabs_.begin(), mesh_tabs_.end(), close), mesh_tabs_.end());
      if(active_mesh_ == close) active_mesh_ = mesh_tabs_.empty() ? std::string() : mesh_tabs_.front();
    }
    if(active_mesh_.empty()) return;
    if(compact_button("Reload 3D Assets")) three_d_.invalidate();
    ImGui::SameLine();
    if(compact_button("Edit Mesh JSON")) documents_.open(active_mesh_, true);
    ImGui::SameLine();
    ImGui::BeginDisabled(documents_.dirty());
    if(compact_button("Reimport Model")) {
      const auto result = sdk::reimport_model(project_.root(), active_mesh_);
      mesh_notice_ = import_diagnostics(result);
      if(result) { documents_.refresh_files(); three_d_.invalidate(); }
    }
    ImGui::EndDisabled();
    if(documents_.dirty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
      ImGui::SetTooltip("Save source/material documents before reimporting.");
    if(!mesh_notice_.empty()) ImGui::TextWrapped("%s", mesh_notice_.c_str());
    three_d_.draw_mesh(project_, active_mesh_);
  }
#endif
}
