#pragma once
#include <imgui.h>
namespace editor {
// Continue a compact action row only when the next control fits. All measures
// use the current font/style, so narrow docks and DPI changes wrap naturally.
inline void toolbar_next(const char *label, float extra_width=0) {
  const auto &style=ImGui::GetStyle();
  const float width=ImGui::CalcTextSize(label).x+style.FramePadding.x*2+extra_width;
  const float right=ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x;
  if(ImGui::GetItemRectMax().x+style.ItemSpacing.x+width<=right) ImGui::SameLine();
}
inline bool literal_selectable(const char *id,const char *label,bool selected) {
  const auto position=ImGui::GetCursorScreenPos();
  const bool clicked=ImGui::Selectable(id,selected,0,{0,ImGui::GetTextLineHeight()});
  auto &draw=*ImGui::GetWindowDrawList();draw.PushClipRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),true);
  draw.AddText(position,ImGui::GetColorU32(ImGuiCol_Text),label);draw.PopClipRect();return clicked;
}
}
