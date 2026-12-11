#pragma once

#include "asset_folders.hpp"
#include "project_file_publication.hpp"
#include "project_paths.hpp"
#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <exception>
#include <filesystem>
#include <string>
#include <utility>

namespace editor {
/// @brief Centres the next popup in the main viewport and sizes it to the editor's dialog width.
/// @param width_em Preferred width in font heights.
/// @param position ImGuiCond_Always keeps a popup that grows centred, so it never runs off the screen.
/// @return The largest size the popup may take.
inline ImVec2 center_creation_popup(float width_em=38.0f,ImGuiCond position=ImGuiCond_Appearing) {
  const auto *viewport=ImGui::GetMainViewport();
  const float font=ImGui::GetFontSize();
  const float max_width=std::max(1.0f,std::min(viewport->WorkSize.x*.9f,font*48.0f));
  const float max_height=std::max(1.0f,viewport->WorkSize.y*.9f);
  const float width=std::min(max_width,font*width_em);
  ImGui::SetNextWindowPos(viewport->GetWorkCenter(),position,ImVec2(.5f,.5f));
  ImGui::SetNextWindowSize(ImVec2(width,0),ImGuiCond_Appearing);
  ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(width,font*24.0f),0),ImVec2(max_width,max_height));
  return ImVec2(max_width,max_height);
}
/// @brief Starts a list that scrolls inside a popup sized by center_creation_popup(), so the row of buttons
/// and the text lines drawn after it stay inside the popup however long the list grows.
/// End the list with ImGui::EndChild().
/// @param id Child window ID.
/// @param max_popup_size The size returned by center_creation_popup().
/// @param footer_lines Lines of text drawn below the buttons (for example an error message).
inline void begin_popup_list(const char *id,ImVec2 max_popup_size,int footer_lines=0) {
  const ImGuiStyle &style=ImGui::GetStyle();
  float footer=style.ItemSpacing.y+ImGui::GetFrameHeight()+style.WindowPadding.y;
  if(footer_lines>0) footer+=style.ItemSpacing.y+ImGui::GetTextLineHeightWithSpacing()*float(footer_lines);
  const float height=std::max(ImGui::GetFrameHeightWithSpacing()*3.0f,max_popup_size.y-ImGui::GetCursorPosY()-footer);
  ImGui::SetNextWindowSizeConstraints(ImVec2(0,0),ImVec2(FLT_MAX,height));
  ImGui::BeginChild(id,ImVec2(0,0),ImGuiChildFlags_AutoResizeY,ImGuiWindowFlags_HorizontalScrollbar);
}
/// @brief Name and folder inputs for one project-relative file path.
///
/// `value` is split into a Name box and a Path (folder) box. A name containing a folder overrides the Path box.
/// @param label Heading shown above the two boxes.
/// @param value Project-relative path, edited in place and rebuilt from both boxes each frame.
/// @param focus_name True to put keyboard focus in the Name box.
/// @param flags Extra flags for the Name box.
/// @return True when the Name box reported Enter (with `ImGuiInputTextFlags_EnterReturnsTrue`).
inline bool input_asset_path(const char *label, std::string &value, bool focus_name,
                             ImGuiInputTextFlags flags = 0) {
  namespace fs = std::filesystem;
  std::string folder, name;
  if(!value.empty()) {
    if(value.back() == '/' || value.back() == '\\') folder = value.substr(0, value.size() - 1);
    else {
      const auto separator = value.find_last_of("/\\");
      if(separator == value.npos) name = value;
      else { folder = value.substr(0, separator); name = value.substr(separator + 1); }
    }
  }

  ImGui::TextUnformatted(label);
  const float width=std::max(0.0f,std::min(ImGui::GetFontSize()*38.0f,ImGui::GetContentRegionAvail().x));
  ImGui::SetNextItemWidth(width);
  if(focus_name) ImGui::SetKeyboardFocusHere();
  const bool submitted = ImGui::InputText("Name", &name, flags | ImGuiInputTextFlags_AutoSelectAll);
  ImGui::SetItemTooltip("The file type adds its extension automatically. Enter a full relative path here to override Path.");
  ImGui::SetNextItemWidth(width);
  ImGui::InputText("Path", &folder);

  const auto name_path = fs::u8path(name);
  if(name.empty()) value = folder.empty() ? std::string() : folder + "/";
  else if(name_path.has_parent_path()) value = name_path.lexically_normal().generic_u8string();
  else value = folder.empty() ? name : (fs::u8path(folder) / name_path).lexically_normal().generic_u8string();
  return submitted;
}

/// @brief One "create a project file" modal: suggests a free name in a conventional folder, then creates the file.
///
/// Every new-file dialog in the editor uses this, so they share one path rule, one folder rule and one layout.
struct NewFileDialog {
  /// @brief Describes one dialog.
  /// @param title Unique modal title.
  /// @param folder Conventional folder for the suggested name.
  /// @param stem Default file name without the suffix.
  /// @param suffix Required file suffix.
  /// @param action Label of the confirm button.
  NewFileDialog(const char *title, const char *folder, const char *stem, const char *suffix, const char *action = "Create")
    : title(title), folder(folder), stem(stem), suffix(suffix), action(action) {}
  /// Unique modal title.
  const char *title;
  /// Conventional folder, created on demand when the new file goes there.
  std::filesystem::path folder;
  /// Default file name without the suffix.
  std::string stem;
  /// Required file suffix, such as ".vfx.json".
  std::string suffix;
  /// Label of the confirm button.
  const char *action = "Create";
  /// Preferred dialog width in font heights.
  float width_em = 38.0f;
  /// Project-relative path being edited, without the suffix.
  std::string path;
  /// Last failure, shown under the buttons.
  std::string error;

  /// @brief Suggests a free name and opens the modal on the next draw().
  /// @param root Project root.
  void request(const std::filesystem::path &root) {
    error.clear();
    try { path = project_file_input_name(suggested_project_file_path(root, folder, stem, suffix), suffix); }
    catch(const std::exception &failure) { path.clear(); error = failure.what(); }
    open_ = true;
  }

  /// @brief Checks the typed path and prepares its folder.
  /// @param root Project root.
  /// @param relative Receives the project-relative path including the suffix.
  /// @return Absolute destination of the new file.
  /// @throws std::runtime_error When the path is invalid or its folder is missing or outside the project.
  std::filesystem::path destination(const std::filesystem::path &root, std::string &relative) const {
    const auto file = project_file_with_suffix(std::filesystem::u8path(path), suffix);
    relative = file.generic_u8string();
    checked_relative_path(relative);
    if(file.filename() == std::filesystem::u8path(suffix)) throw std::runtime_error("Enter a file name.");
    if(file.parent_path() == folder) ensure_asset_folder(root, folder);
    return new_project_file(root, file);
  }

  /// @brief Draws the modal while it is open.
  /// @tparam Extra Callable `bool()` drawing extra inputs above the path; returns false while they are incomplete.
  /// @tparam Create Callable `void(const std::filesystem::path &destination, const std::string &relative)` that
  ///   writes the file; it throws to keep the dialog open with the error.
  /// @param root Project root.
  /// @param extra Draws the dialog's own inputs.
  /// @param create Creates the file at the checked destination.
  template<class Extra, class Create> void draw(const std::filesystem::path &root, Extra &&extra, Create &&create) {
    if(std::exchange(open_, false)) ImGui::OpenPopup(title);
    if(ImGui::IsPopupOpen(title)) center_creation_popup(width_em);
    if(!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
    const bool ready = extra();
    const bool enter = input_asset_path("Name and path", path, ImGui::IsWindowAppearing(), ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SetItemTooltip("Project-relative folder and name. %s is added automatically.", suffix.c_str());
    const bool enabled = ready && !path.empty();
    ImGui::BeginDisabled(!enabled);
    const bool confirm = ImGui::Button(action);
    ImGui::EndDisabled();
    if(enabled && (confirm || enter)) {
      try {
        std::string relative;
        const auto file = destination(root, relative);
        create(file, relative);
        ImGui::CloseCurrentPopup();
      } catch(const std::exception &failure) { error = failure.what(); }
    }
    ImGui::SameLine();
    if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
    if(!error.empty()) ImGui::TextWrapped("%s", error.c_str());
    ImGui::EndPopup();
  }

private:
  bool open_ = false;
};
}
