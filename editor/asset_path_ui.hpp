#pragma once

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>
#include <algorithm>
#include <filesystem>
#include <string>

namespace editor {
inline void center_creation_popup(float width_em=38.0f) {
  const auto *viewport=ImGui::GetMainViewport();
  const float font=ImGui::GetFontSize();
  const float max_width=std::max(1.0f,std::min(viewport->WorkSize.x*.9f,font*48.0f));
  const float max_height=std::max(1.0f,viewport->WorkSize.y*.9f);
  const float width=std::min(max_width,font*width_em);
  ImGui::SetNextWindowPos(viewport->GetWorkCenter(),ImGuiCond_Appearing,ImVec2(.5f,.5f));
  ImGui::SetNextWindowSize(ImVec2(width,0),ImGuiCond_Appearing);
  ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(width,font*24.0f),0),ImVec2(max_width,max_height));
}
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
}
