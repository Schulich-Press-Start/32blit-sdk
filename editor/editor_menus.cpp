#include "editor_app.hpp"
#include "numeric_field.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <utility>

namespace editor {
  namespace {
    namespace fs = std::filesystem;
  }

  bool Editor::draw_header(Appearance &appearance) {
#ifndef __EMSCRIPTEN__
    const bool can_start = !project_.active() && !connected_ && !busy_ && !tiled_import_.active() && !light_bake_.active();
    bool show_attach = false;
#endif
    bool exit = false;
    // Save, Revert, Undo and Redo act on the document of the panel the user last worked in
    // (Workspace::edit_panel()); the menu items name the file they change.
    auto &edited = commands_.active(workspace_.edit_panel());
    const bool can_save = edited.dirty();
    const bool can_save_all = has_unsaved_files();
    const bool can_undo = edited.can_history(false);
    const bool can_redo = edited.can_history(true);
    // Menu labels keep the kind of file and add its name, for example "Save Scene (main.scene)"; the tooltip shows
    // the project paths.
    const char *edit_kind = edited.kind();
    // The file Undo, Redo and Revert change.
    const std::string edit_path = edited.path();
    std::string save_label, save_paths;
    edited.save_label(save_label, save_paths);
    bool save = false, save_all = false, revert = false, undo = false, redo = false;
#ifndef __EMSCRIPTEN__
    bool undo_rename = false, redo_rename = false;
    // A start command saves first, so it runs after the menus, like Save All.
    const char *run_command = nullptr;
    std::function<void()> run;
    const auto run_game = [&](const char *command, Project::Launch mode) {
      run_command = command;
      run = [this, mode] { start_game(mode); };
    };
#endif
    bool render_settings_error = false;
    if(ImGui::BeginMenuBar()) {
      if(ImGui::BeginMenu("File")) {
#ifdef _WIN32
        if(ImGui::MenuItem("New Project...", nullptr, false, can_start)) {
          new_project_3d_ = -1;
          new_project_.request(project_.loaded() ? project_.root().parent_path() : documents_folder());
        }
        if(ImGui::MenuItem("Open Project...", nullptr, false, can_start)) open_project_requested_ = true;
        if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled) && !can_start)
          ImGui::SetTooltip("Stop or disconnect the game before switching projects.");
#endif
        if(ImGui::BeginMenu("New",project_.loaded())) {
          if(ImGui::MenuItem("2D Scene...")) {new_viewport_kind_=0;workspace_.show(Workspace::SceneViewportPanel,true);}
#ifndef __EMSCRIPTEN__
          if(ImGui::MenuItem("3D Scene...")) {new_viewport_kind_=1;workspace_.show(Workspace::SceneViewportPanel,true);}
#endif
          if(ImGui::MenuItem("Tilemap...")) {new_viewport_kind_=2;workspace_.show(Workspace::SceneViewportPanel,true);}
          if(ImGui::MenuItem("UI layout...")) documents_.request_new_ui_layout();
          if(ImGui::MenuItem("Audio cue file...")) documents_.request_new_audio();
          if(ImGui::MenuItem("Input bindings...")) documents_.request_new_input_bindings();
          if(ImGui::MenuItem("VFX / particles...")) documents_.request_new_vfx();
#ifndef __EMSCRIPTEN__
          if(ImGui::MenuItem("Material...")) documents_.request_new_material();
#endif
          ImGui::EndMenu();
        }
        if(ImGui::BeginMenu("Import", project_.loaded())) {
#ifndef __EMSCRIPTEN__
          if(ImGui::MenuItem("Model...")) documents_.request_import_model();
          if(ImGui::IsItemHovered()) ImGui::SetTooltip("OBJ, glTF, GLB or FBX. glTF and GLB also bring skeletons and animations.");
          if(ImGui::MenuItem("Tiled Map...",nullptr,false,!can_save_all&&!tiled_import_.active())) show_tiled_import_=true;
#endif
          if(ImGui::MenuItem("Font...")) documents_.request_import_font();
          ImGui::EndMenu();
        }
        if(ImGui::MenuItem("Open File...", nullptr, false, project_.loaded())) documents_.request_open();
        save = ImGui::MenuItem(save_label.c_str(), "Ctrl+S", false, can_save);
        if(!save_paths.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
          ImGui::SetTooltip("%s%s", save_paths.c_str(), edited.save_note());
        save_all = ImGui::MenuItem("Save All", "Ctrl+Shift+S", false, can_save_all);
        if(edited.revertible())
          revert = ImGui::MenuItem((file_label(std::string("Revert ") + edit_kind, edit_path) + "...").c_str(), nullptr, false, edited.can_revert());
        bool can_change_rendering = project_.loaded() && !can_save_all;
#ifndef __EMSCRIPTEN__
        draw_safety_menu();
        can_change_rendering = can_change_rendering && can_start;
#endif
        if(ImGui::BeginMenu("Project Rendering", can_change_rendering)) {
          const auto settings = project_.render_settings();
          if(ImGui::IsWindowAppearing()) {
            render_fps_draft_ = settings.render_fps;
            motion_interpolation_draft_ = settings.motion_interpolation;
          }
#ifndef __EMSCRIPTEN__
          const auto selected = project_.render_profile3d();
          const auto save_profile = [&](sdk::RenderProfile3D profile) {
            try {
              project_.set_render_profile3d(profile);
              documents_.reload_saved_file("blit-project.json");
            } catch(const std::exception &error) { render_settings_error_ = error.what(); render_settings_error = true; }
          };
          if(ImGui::BeginMenu("3D Resolution")) {
            const auto choose = [&](sdk::RenderProfile3D size, const char *label) {
              const bool checked = selected.width == size.width && selected.height == size.height;
              if(ImGui::MenuItem(label, nullptr, checked) && !checked) save_profile(sdk::resize_render_profile3d(selected, size));
            };
            choose({}, "Build default");
            for(const auto profile : sdk::render_profiles3d) {
              const auto label = sdk::render_profile3d_key(profile);
              choose(profile, label.c_str());
            }
            ImGui::Separator();
            ImGui::TextDisabled("Game and Preview resolution and game-frame aspect.");
            ImGui::TextDisabled("Authoring raster and editor window size stay independent.");
            ImGui::TextDisabled("Resolution is saved immediately · next player launch");
            ImGui::EndMenu();
          }
          item_tooltip("The next Run or Live Run configures this size.\nPreview requires its matching generic player.");
          if(ImGui::BeginMenu("Guard band", selected.selected())) {
            for(const auto columns : sdk::render_guard_bands3d) {
              const auto label = columns ? std::to_string(columns) + " columns" : std::string("Off");
              const bool checked = selected.guard_band == columns;
              if(ImGui::MenuItem(label.c_str(), nullptr, checked) && !checked) {
                auto profile = selected;
                profile.guard_band = columns;
                save_profile(profile);
              }
            }
            ImGui::Separator();
            ImGui::TextDisabled("Extra columns rendered around the game screen for 3D reprojection.");
            ImGui::TextDisabled("Guard band is saved immediately · next build");
            ImGui::EndMenu();
          }
          item_tooltip(selected.selected()
            ? "Renders a larger frame than the screen so reprojection has real pixels at the edges.\nApplies to desktop and Linux builds only; 32blit and web builds ignore it.\nThe next Run or Live Run configures it; the editor's views never use it."
            : "Choose a 3D Resolution first: the guard band is saved with it.");
          if(ImGui::BeginMenu("3D Frame Mode", project_.scenes_3d() != Scenes3D::Off)) {
            const auto choose = [&](sdk::ReprojectionMode3D mode, const char *label, const char *about) {
              const bool checked = settings.frame_mode == mode;
              if(ImGui::MenuItem(label, nullptr, checked) && !checked) {
                auto changed = settings;
                changed.frame_mode = mode;
                change_project([&] { project_.set_render_settings(changed); });
              }
              item_tooltip("%s", about);
            };
            choose(sdk::ReprojectionMode3D::Off, "Off",
              "Draws each frame, then shows it. Controls respond at once, and it needs no extra memory.\n"
              "Start here, and change it only if the game is too slow on a handheld.");
            choose(sdk::ReprojectionMode3D::Overlap, "Overlap",
              "Draws the next frame on a second processor core while your game does its other work.\n"
              "The picture stays exact, but controls respond one frame later. It gains nothing on one core.");
            choose(sdk::ReprojectionMode3D::Always, "Always",
              "Shifts the last picture to follow the camera while the next one is drawn, so turning and walking look smooth.\n"
              "Edges can smear, moving meshes move in steps, and it takes about 1 to 2 MB and part of every frame.\n"
              "For worlds that are mostly still. A guard band makes the edges cleaner.");
            choose(sdk::ReprojectionMode3D::Adaptive, "Adaptive",
              "Works like Off while the game is fast enough, and like Always while it is not.\n"
              "For games where only some places are slow.");
            ImGui::Separator();
            ImGui::TextDisabled("Saved at once, for the next start.");
            ImGui::TextDisabled("Scenes with a Rope3D always use Off.");
            ImGui::TextDisabled("Scenes with a Flat camera use Off instead of Always and Adaptive.");
            ImGui::EndMenu();
          // The tooltip would cover the choices of the open menu.
          } else item_tooltip("%s", project_.scenes_3d() == Scenes3D::Off ? "Turn on File > 3D Game first."
            : "How the game makes 3D frames. It changes speed and smoothness, not your scenes.\n"
              "A game whose code uses its own Reprojection3D ignores it.");
          const bool mipmaps = settings.mipmaps.value_or(false);
          if(ImGui::MenuItem("Smooth distant textures (mipmaps)", nullptr, mipmaps, project_.scenes_3d() != Scenes3D::Off)) {
            auto changed = settings;
            changed.mipmaps = !mipmaps;
            change_project([&] { project_.set_render_settings(changed); });
          }
          item_tooltip("%s", project_.scenes_3d() == Scenes3D::Off ? "Turn on File > 3D Game first."
            : "Stops distant bricks and tiles from flickering, and makes the game a little slower.");
          const bool sharp = selected.output_scale == 2, can_sharpen = sdk::supported_render_output_scale3d(selected, 2);
          if(ImGui::MenuItem("Sharp text and HUD (2x)", nullptr, sharp, can_sharpen)) {
            auto profile = selected;
            profile.output_scale = sharp ? 1 : 2;
            save_profile(profile);
          }
          item_tooltip(can_sharpen
            ? "Draws text and HUD at twice the 3D resolution. The 3D picture keeps its size and is enlarged.\nFonts and HUD art need a larger version to look sharper; positions must use the screen size.\nCosts over 1 ms per frame on a handheld, plus drawing the larger HUD. The next Run builds it."
            : "Choose a 3D Resolution of 160x120 or 320x240 first.");
          ImGui::Separator();
#endif
          ImGui::TextUnformatted("Render target (FPS)");ImGui::SameLine();
          numeric_edit<int>("##Render target FPS",sdk::FieldType::Int32,render_fps_draft_,render_fps_draft_,ImGui::GetFontSize()*5,1.0f,1,240);
          item_tooltip("Target 1-240 FPS; actual rendering speed depends on the game and device.\nSimulation stays at 100 Hz.");
          ImGui::Checkbox("Motion interpolation", &motion_interpolation_draft_);
          item_tooltip("Opt-in interpolation between fixed updates; no generated frames.\nDisabled by default.");
          const bool valid = render_fps_draft_ >= 1 && render_fps_draft_ <= 240;
          const bool changed = render_fps_draft_ != settings.render_fps ||
            motion_interpolation_draft_ != settings.motion_interpolation;
          ImGui::BeginDisabled(!valid || !changed);
          if(ImGui::Button("Save Rendering")) {
            try {
              auto edited_settings = settings;
              edited_settings.render_fps = static_cast<uint16_t>(render_fps_draft_);
              edited_settings.motion_interpolation = motion_interpolation_draft_;
              project_.set_render_settings(edited_settings);
              documents_.reload_saved_file("blit-project.json");
            } catch(const std::exception &error) { render_settings_error_ = error.what(); render_settings_error = true; }
          }
          ImGui::EndDisabled();
          if(!valid) ImGui::TextDisabled("Enter an integer from 1 to 240.");
          ImGui::TextDisabled("Saved to project; the next start applies it.");
          ImGui::TextDisabled("Restart the player after changing settings.");
          ImGui::EndMenu();
        }
#ifndef __EMSCRIPTEN__
        draw_scenes_3d_item();
#endif
        draw_startup_scene_menu();
        if(ImGui::MenuItem("Collision Categories...", nullptr, false, project_.loaded())) collision_categories_dialog_.open(project_);
        item_tooltip("Name the kinds of thing that 2D and 3D colliders detect, for their category and mask fields.");
#ifndef __EMSCRIPTEN__
        ImGui::Separator();
        show_attach = ImGui::MenuItem("Attach to Running Game...", nullptr, false, can_start);
        if(project_.build_configured()) {
          ImGui::Separator();
          if(ImGui::MenuItem("Reconfigure", nullptr, false, can_start)) project_.reconfigure();
        }
        ImGui::Separator();
        exit = ImGui::MenuItem("Exit");
#endif
        ImGui::EndMenu();
      }
      if(ImGui::BeginMenu("Edit")) {
        // Name the file Ctrl+Z changes.
        undo = ImGui::MenuItem(file_label(std::string("Undo ") + edit_kind + " Edit", edit_path).c_str(), "Ctrl+Z", false, can_undo);
        redo = ImGui::MenuItem(file_label(std::string("Redo ") + edit_kind + " Edit", edit_path).c_str(), "Ctrl+Y", false, can_redo);
#ifndef __EMSCRIPTEN__
        ImGui::Separator();
        undo_rename = ImGui::MenuItem("Undo Project Rename", nullptr, false, can_project_history(false));
        item_tooltip("Restore saved keys/references and earlier scene history. Undo later affected scene edits, then Save All if unsaved; external changes are never overwritten.");
        redo_rename = ImGui::MenuItem("Redo Project Rename", nullptr, false, can_project_history(true));
        item_tooltip("Restore the saved renamed branch and its scene history. Undo later affected scene edits, then Save All if unsaved; external changes are never overwritten.");
#endif
        ImGui::EndMenu();
      }
      if(ImGui::BeginMenu("View")) {
        appearance.draw_menu_item();
        workspace_.draw_view_menu();
#ifndef __EMSCRIPTEN__
        three_d_.draw_viewport_size_menu(project_);
#endif
        ImGui::EndMenu();
      }
      if(ImGui::BeginMenu("Shortcuts")) {
        if(ImGui::BeginMenu("Frame Selection")) {
          for(int key = ImGuiKey_A; key <= ImGuiKey_Z; ++key) {
            const auto choice = static_cast<ImGuiKey>(key);
            if(ImGui::MenuItem(ImGui::GetKeyName(choice), nullptr, frame_key_ == choice)) frame_key_ = choice;
          }
          ImGui::EndMenu();
        }
        if(ImGui::BeginMenu("Pan + left drag")) {
          const std::pair<ImGuiKey, const char *> options[] = {
            {ImGuiMod_Shift, "Shift"}, {ImGuiKey_Space, "Space"}, {ImGuiMod_Alt, "Alt"}
          };
          for(const auto &[key, name] : options)
            if(ImGui::MenuItem(name, nullptr, pan_key_ == key)) pan_key_ = key;
          ImGui::EndMenu();
        }
        ImGui::EndMenu();
      }
#ifndef __EMSCRIPTEN__
      const auto disconnect = [this] {
        if(!ImGui::MenuItem("Disconnect", nullptr, false, connected_ && !busy_)) return;
        auto_connect_ = false;
        submit({Operation::Disconnect});
      };
      if(ImGui::BeginMenu("Game")) {
        if(ImGui::MenuItem("Refresh entities", "F5", false, has_world_ && !busy_)) submit({Operation::Entities});
        if(ImGui::MenuItem("Pause", nullptr, false, connected_ && !busy_ && !paused_)) submit({Operation::Pause});
        if(ImGui::MenuItem("Step 10 ms", nullptr, false, connected_ && !busy_ && paused_)) submit({Operation::Step});
        if(ImGui::MenuItem("Resume", nullptr, false, connected_ && !busy_ && paused_)) submit({Operation::Resume});
        disconnect();
        ImGui::EndMenu();
      }
      if(project_.has_scene_preview() || project_.has_packaged_game() || project_.build_configured()) {
        // Only what works now is shown. A short wait, such as a reply or a light bake, greys the items instead, so they
        // do not flicker.
        const bool in_game = project_.active() || connected_;
        if(project_.scene_preview_running()) {
          if(ImGui::MenuItem("Restart Preview", nullptr, false, !busy_)) {
            run_command = "Restart Preview";
            run = [this] {
              project_.restart_scene_preview();
              if(connected_) submit({Operation::Disconnect});
              auto_connect_ = true;
            };
          }
          if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Play the same scene again from the start.\nSaves your changes first.");
        } else if(!in_game && project_.has_scene_preview()) {
          const auto &scene_path = preview_scene_path();
          if(ImGui::MenuItem("Preview", nullptr, false, can_start)) run_game("Preview", Project::Launch::ScenePreview);
          if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Play the scene %s without building. Your own C++ code does not run.\nSaves your changes first.\n%s", scene_path.c_str(),
              project_.scene_preview_prerequisite().empty() ? "Uses the project's selected game/preview 3D profile." : project_.scene_preview_prerequisite().c_str());
        }
        if(!in_game && project_.has_packaged_game() && ImGui::MenuItem("Play", nullptr, false, can_start)) start_game(Project::Launch::PackagedGame);
        if(!in_game && project_.build_configured()) {
          if(ImGui::MenuItem("Run", nullptr, false, can_start)) run_game("Run", Project::Launch::Build);
          if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Build your game and play it.\nSaves your changes first.");
          if(ImGui::MenuItem("Live Run", nullptr, false, can_start)) run_game("Live Run", Project::Launch::Dev);
          if(ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
            ImGui::SetTooltip("Play your game and update it each time you save.\nSaves your changes first.");
        }
        if(project_.active()) {
          if(ImGui::MenuItem("Stop")) {
            project_.stop();
            auto_connect_ = false;
            if(connected_) submit({Operation::Disconnect});
          }
        } else if(connected_) disconnect();
      }
      if(connected_)
        ImGui::TextDisabled("%s", paused_ ? "Paused" : "Running");
      if(connected_)
        ImGui::TextDisabled("Connected%s%s%s", title_.empty() ? "" : " to ", title_.c_str(),
                            has_world_ ? "" : " (no World)");
      else if(busy_) ImGui::TextDisabled("Connecting...");
      else if(project_.failed()) {
        ImGui::PushStyleColor(ImGuiCol_Text, warning_text_color());
        if(ImGui::MenuItem(project_.status().c_str())) show_log();
        ImGui::PopStyleColor();
      }
      else if(project_.loaded() && project_.status() != "Ready") ImGui::TextDisabled("%s", project_.status().c_str());
      else ImGui::TextDisabled("Disconnected");
      if((project_.loaded() || !feedback_.empty()) && ImGui::BeginItemTooltip()) {
        if(project_.loaded()) ImGui::Text("%s: %s", project_.name().c_str(), project_.status().c_str());
        if(project_.failed() && !connected_ && !busy_) ImGui::TextUnformatted("Click to show the Build / Game Log.");
        if(!feedback_.empty()) ImGui::TextUnformatted(feedback_.c_str());
        ImGui::EndTooltip();
      }
      draw_safety_status();
#endif
      ImGui::EndMenuBar();
    }
    if(render_settings_error) ImGui::OpenPopup("Project Rendering Conflict");
    if(ImGui::BeginPopupModal("Project Rendering Conflict", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextWrapped("%s", render_settings_error_.c_str());
      if(ImGui::Button("Close")) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
    if(collision_categories_dialog_.draw(project_)) documents_.reload_saved_file("blit-project.json");
    if(!ImGui::GetTopMostPopupModal()) {
      constexpr auto global = ImGuiInputFlags_RouteGlobal;
      if(can_save_all) save_all |= ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S, global);
      if(can_save) save |= ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_S, global);
      if(!ImGui::GetIO().WantTextInput) {
        if(can_undo) undo |= ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Z, global);
        if(can_redo) redo |= ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z, global) ||
                             ImGui::Shortcut(ImGuiMod_Ctrl | ImGuiKey_Y, global);
      }
    }
    if(save_all) save_all_files();
    else if(save) edited.save();
#ifndef __EMSCRIPTEN__
    if(run) save_then_run(run_command, run);
    draw_save_problems();
#endif
    if(undo || redo) edited.history(redo);
#ifndef __EMSCRIPTEN__
    if(undo_rename || redo_rename) {
      try { project_rename_history(redo_rename); }
      catch(const std::exception &error) { rename_history_error_ = error.what(); ImGui::OpenPopup("Project Rename Conflict"); }
    }
    if(ImGui::BeginPopupModal("Project Rename Conflict", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextWrapped("%s", rename_history_error_.c_str());
      if(ImGui::Button("Close")) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
#endif
    if(revert) {
      revert_path_ = edit_path;
      revert_note_ = edited.revert_note();
      revert_ = edited.revert();
      ImGui::OpenPopup("Revert unsaved changes?");
    }
    if(ImGui::BeginPopupModal("Revert unsaved changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
      ImGui::TextWrapped("Discard unsaved changes to %s?", revert_path_.c_str());
      if(revert_note_) ImGui::TextUnformatted(revert_note_);
      if(ImGui::Button("Discard Changes")) {
        std::exchange(revert_, {})();
        ImGui::CloseCurrentPopup();
      }
      ImGui::SameLine();
      if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
      ImGui::EndPopup();
    }
#ifdef _WIN32
    new_project_.draw(project_.root(), [this] {
      ImGui::TextUnformatted("What kind of game is it?");
      const auto kind = [&](const char *label, int value, const char *about) {
        ImGui::RadioButton(label, &new_project_3d_, value);
        ImGui::SameLine(ImGui::GetFontSize() * 4);
        ImGui::AlignTextToFramePadding();
        wrapped_hint("%s", about);
      };
      kind("3D", 1, "Starts with a floor, a camera and a light.");
      kind("2D", 0, "Starts with an empty scene for sprites and tilemaps.");
      wrapped_hint("You get a C++ game in a new folder. File > 3D Game changes the kind later.");
      ImGui::Spacing();
      if(ImGui::Button("Browse for folder...")) {
        try {
          const auto owner = static_cast<HWND>(ImGui::GetMainViewport()->PlatformHandleRaw);
          if(auto parent = pick_project_folder(owner, true); !parent.empty())
            new_project_.path = (parent / fs::u8path(new_project_.path).filename()).generic_u8string();
        } catch(const std::exception &error) { new_project_.error = error.what(); }
      }
      return new_project_3d_ >= 0;
    }, [this](const fs::path &folder, const std::string &name) {
      check_project_name(name);
      new_project_request_ = NewProject{folder, new_project_3d_ == 1};
    }, [this] { if(new_project_3d_ < 0) ImGui::TextDisabled("Choose 3D or 2D to continue."); });
#endif
#ifndef __EMSCRIPTEN__
    draw_attach_dialog(show_attach);
#endif
    return !exit;
  }
}
