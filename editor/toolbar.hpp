#pragma once
#include <algorithm>
#include <cmath>
#include <imgui.h>
#include <string_view>
namespace editor {
// Continue a compact action row only when the next control fits. All measures
// use the current font/style, so narrow docks and DPI changes wrap naturally.
inline void toolbar_next(const char *label, float extra_width=0) {
  const auto &style=ImGui::GetStyle();
  const float width=ImGui::CalcTextSize(label).x+style.FramePadding.x*2+extra_width;
  const float right=ImGui::GetWindowPos().x+ImGui::GetWindowContentRegionMax().x;
  if(ImGui::GetItemRectMax().x+style.ItemSpacing.x+width<=right) ImGui::SameLine();
}
// SmallButton removes vertical padding entirely. Keep these controls compact but give the label breathing room.
inline bool compact_button(const char *label) {
  const auto &style = ImGui::GetStyle();
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(style.FramePadding.x, style.FramePadding.y * 0.5f));
  const bool clicked = ImGui::Button(label);
  ImGui::PopStyleVar();
  return clicked;
}
// Center short numeric input text without changing its frame width or position.
inline float centered_input_padding(float frame_width,std::string_view text) {
  const auto &style=ImGui::GetStyle();
  const float text_width=text.empty()?0.0f:ImGui::CalcTextSize(text.data(),text.data()+text.size()).x;
  const float inner_width=std::max(0.0f,frame_width-2.0f*style.FramePadding.x);
  return style.FramePadding.x+std::max(0.0f,(inner_width-text_width)*.5f);
}
// Small font-independent reset glyph for removing a local field override.
inline bool reset_icon_button(const char *id) {
  const float size=ImGui::GetFrameHeight();
  const bool clicked=ImGui::InvisibleButton(id,{size,size});
  const bool hovered=ImGui::IsItemHovered();
  const ImVec2 min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
  auto &draw=*ImGui::GetWindowDrawList();
  const auto &style=ImGui::GetStyle();
  if(hovered) draw.AddRectFilled(min,max,ImGui::GetColorU32(ImGuiCol_FrameBgHovered),style.FrameRounding);
  const ImVec2 center((min.x+max.x)*.5f,(min.y+max.y)*.5f);
  const float radius=size*.25f,end=5.3f,tangent=end+1.57079632679f;
  const ImU32 color=ImGui::GetColorU32(hovered?ImGuiCol_Text:ImGuiCol_TextDisabled);
  draw.PathClear();draw.PathArcTo(center,radius,.55f,end,18);draw.PathStroke(color,ImDrawFlags_None,1.5f);
  const ImVec2 tip(center.x+std::cos(end)*radius,center.y+std::sin(end)*radius);
  const ImVec2 base(tip.x-std::cos(tangent)*size*.18f,tip.y-std::sin(tangent)*size*.18f);
  const ImVec2 normal(-std::sin(tangent)*size*.11f,std::cos(tangent)*size*.11f);
  draw.AddTriangleFilled(tip,{base.x+normal.x,base.y+normal.y},{base.x-normal.x,base.y-normal.y},color);
  return clicked;
}
inline bool literal_selectable(const char *id,const char *label,bool selected,float label_offset=0.0f) {
  const auto position=ImGui::GetCursorScreenPos();
  const bool clicked=ImGui::Selectable(id,selected,0,{0,ImGui::GetTextLineHeight()});
  auto &draw=*ImGui::GetWindowDrawList();draw.PushClipRect(ImGui::GetItemRectMin(),ImGui::GetItemRectMax(),true);
  draw.AddText(ImVec2(position.x+label_offset,position.y),ImGui::GetColorU32(ImGuiCol_Text),label);draw.PopClipRect();return clicked;
}
inline bool disclosure_tree_row(const char *id,std::string_view label,ImGuiTreeNodeFlags flags) {
  return ImGui::TreeNodeEx(id,flags,"%.*s",static_cast<int>(label.size()),label.data());
}
inline bool disclosure_separator_row(const char *id,std::string_view label,ImGuiTreeNodeFlags flags) {
  const bool open=ImGui::TreeNodeEx(id,flags,"");
  const ImVec2 min=ImGui::GetItemRectMin(),max=ImGui::GetItemRectMax();
  const ImVec2 text_size=ImGui::CalcTextSize(label.data(),label.data()+label.size());
  const auto &style=ImGui::GetStyle();
  const float text_x=min.x+ImGui::GetTreeNodeToLabelSpacing()+style.ItemSpacing.x*2.0f;
  const float line_y=std::floor((min.y+max.y)*.5f);
  const float left_end=text_x-style.ItemSpacing.x;
  const float right_start=text_x+text_size.x+style.ItemSpacing.x;
  const ImU32 line=ImGui::GetColorU32(ImGuiCol_Separator);
  auto &draw=*ImGui::GetWindowDrawList();
  draw.AddLine({min.x+ImGui::GetTreeNodeToLabelSpacing(),line_y},{left_end,line_y},line);
  draw.AddLine({right_start,line_y},{max.x,line_y},line);
  draw.AddText({text_x,(min.y+max.y-text_size.y)*.5f},ImGui::GetColorU32(ImGuiCol_Text),label.data(),label.data()+label.size());
  return open;
}
// Reusable constrained split geometry for adjacent asset and inspector panes.
enum class SplitAxis { Columns, Rows };
struct SplitPanelLayout {
  SplitAxis axis;
  ImVec2 available;
  float total, gap, first, second, minimum_first, minimum_second;
};
inline SplitPanelLayout split_panel_layout(ImVec2 available, SplitAxis axis, float gap, float ratio,
                                           float minimum_first, float minimum_second) {
  const bool columns = axis == SplitAxis::Columns;
  const float extent = columns ? available.x : available.y;
  gap = std::clamp(gap, 0.0f, std::max(0.0f, extent));
  const float total = std::max(0.0f, extent - gap);
  const float min_first = std::min(total * 0.4f, std::max(0.0f, minimum_first));
  const float min_second = std::min(total * 0.4f, std::max(0.0f, minimum_second));
  const float first = std::clamp(std::floor(total * std::clamp(ratio, 0.05f, 0.95f)), min_first,
                                 std::max(min_first, total - min_second));
  return {axis, available, total, gap, first, total - first, min_first, min_second};
}
inline void split_panel_handle(const char *id, const SplitPanelLayout &panel, float &ratio) {
  const bool columns = panel.axis == SplitAxis::Columns;
  const ImVec2 size = columns ? ImVec2(panel.gap, panel.available.y) : ImVec2(panel.available.x, panel.gap);
  ImGui::InvisibleButton(id, size);
  const bool hovered = ImGui::IsItemHovered();
  const bool active = ImGui::IsItemActive();
  if(hovered || active) ImGui::SetMouseCursor(columns ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeNS);
  if(active && panel.total > 1.0f) {
    const float delta = columns ? ImGui::GetIO().MouseDelta.x : ImGui::GetIO().MouseDelta.y;
    const float dragged = std::clamp(panel.first + delta, panel.minimum_first, panel.total - panel.minimum_second);
    ratio = dragged / panel.total;
  }
  const ImVec2 p0 = ImGui::GetItemRectMin(), p1 = ImGui::GetItemRectMax();
  const ImU32 color = ImGui::GetColorU32(active ? ImGuiCol_SeparatorActive : hovered ? ImGuiCol_SeparatorHovered : ImGuiCol_Separator);
  auto &draw = *ImGui::GetWindowDrawList();
  if(columns) {
    const float mid_x = std::floor((p0.x + p1.x) * 0.5f);
    draw.AddLine({mid_x, p0.y}, {mid_x, p1.y}, color, hovered || active ? 2.0f : 1.0f);
    const float handle_h = std::min(36.0f, (p1.y - p0.y) * 0.25f);
    const float mid_y = (p0.y + p1.y) * 0.5f;
    draw.AddRectFilled({mid_x - 1.5f, mid_y - handle_h * 0.5f}, {mid_x + 1.5f, mid_y + handle_h * 0.5f}, color, 1.5f);
  } else {
    const float mid_y = std::floor((p0.y + p1.y) * 0.5f);
    draw.AddLine({p0.x, mid_y}, {p1.x, mid_y}, color, hovered || active ? 2.0f : 1.0f);
    const float handle_w = std::min(36.0f, (p1.x - p0.x) * 0.25f);
    const float mid_x = (p0.x + p1.x) * 0.5f;
    draw.AddRectFilled({mid_x - handle_w * 0.5f, mid_y - 1.5f}, {mid_x + handle_w * 0.5f, mid_y + 1.5f}, color, 1.5f);
  }
}

}
