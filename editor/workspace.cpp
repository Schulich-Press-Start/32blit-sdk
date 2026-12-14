#include "workspace.hpp"

#include <fstream>

namespace editor {
  using Json = nlohmann::json;

  std::optional<Json> read_layout_file(const std::filesystem::path &file) {
    if(!std::filesystem::exists(file)) return std::nullopt;
    std::ifstream in(file);
    Json layout = Json::parse(in, nullptr, false);
    if(!layout.is_object()) return std::nullopt;
    return layout;
  }

  void Workspace::draw_view_menu() {
    const bool right_visible=right_ && region_open(Right);
    if(ImGui::MenuItem("Right panel",nullptr,right_visible)) {
      if(right_visible) right_=false;
      else {right_=true;if(!region_open(Right)) show(EntitiesPanel,true);}
    }
    const bool bottom_visible=bottom_ && region_open(Bottom);
    if(ImGui::MenuItem("Bottom panel",nullptr,bottom_visible)) {
      if(bottom_visible) bottom_=false;
      else {bottom_=true;if(!region_open(Bottom)) show(FilesPanel);}
    }
  }

  void Workspace::show(PanelId index, bool focus) {
    panels_[index].open = panels_[index].select = true;
    if(panels_[index].region == Main) active_main_ = index;
    else if(panels_[index].region==Right) right_=true;
    else if(panels_[index].region==Bottom) bottom_=true;
    if(focus) focus_request_ = index;
  }

  Json Workspace::to_json() const {
    Json panels = Json::array();
    for(const auto &panel : panels_) panels.push_back({{"name", panel.name}, {"region", region_name(panel.region)}, {"open", panel.open}});
    return Json{{"right", right_}, {"bottom", bottom_}, {"top_ratio", top_ratio_}, {"left_ratio", left_ratio_},
                {"primary_top_ratio", primary_top_ratio_}, {"primary_left_ratio", primary_left_ratio_},
                {"active_main", panels_[active_main_].name}, {"panels", panels}};
  }

  void Workspace::apply_json(const Json &json) {
    // Every key is applied to a copy first, so a wrong-typed value leaves the current layout untouched.
    Workspace next = *this;
    next.right_ = json.value("right", right_);
    next.bottom_ = json.value("bottom", bottom_);
    next.top_ratio_ = json.value("top_ratio", top_ratio_);
    next.left_ratio_ = json.value("left_ratio", left_ratio_);
    next.primary_top_ratio_ = json.value("primary_top_ratio", primary_top_ratio_);
    next.primary_left_ratio_ = json.value("primary_left_ratio", primary_left_ratio_);
    for(const auto &saved : json.value("panels", Json::array())) {
      const std::string name = saved.value("name", std::string());
      for(auto &panel : next.panels_) {
        if(name != panel.name) continue;
        panel.open = saved.value("open", panel.open);
        if(const auto region = region_from(saved.value("region", std::string()))) panel.region = *region;
      }
    }
    const std::string active = json.value("active_main", std::string());
    for(int i = 0; i < PanelCount; ++i) {
      if(active != next.panels_[i].name || next.panels_[i].region != Main) continue;
      next.active_main_ = static_cast<PanelId>(i);
      // Without this one-shot selection, Main's new tab bar would select its first tab and overwrite active_main_.
      next.panels_[i].select = true;
    }
    *this = next;
  }

  std::optional<Workspace::Region> Workspace::region_from(const std::string &name) {
    if(name == "main") return Main;
    if(name == "right") return Right;
    if(name == "bottom") return Bottom;
    return std::nullopt;
  }

  bool Workspace::region_open(Region region) const {
    for(const auto &panel : panels_) if(panel.region == region && panel.open) return true;
    return false;
  }

  float Workspace::split(const char *id, ImVec2 pos, ImVec2 size, ImGuiAxis axis, float gap, float &ratio) {
    const bool horizontal = axis == ImGuiAxis_X;
    const float total = (horizontal ? size.x : size.y) - gap;
    const float minimum = ImGui::GetFrameHeight() * 2.5f;
    // The same unit-tested rule as split_pane: ratio clamp plus per-pane minimums.
    float first = split_first_extent(total, ratio, minimum, minimum);
    float second = total - first;
    if(horizontal) pos.x += first;
    else pos.y += first;
    const ImRect bar(pos, {pos.x + (horizontal ? gap : size.x), pos.y + (horizontal ? size.y : gap)});
    const float limit = std::min(minimum, total * .4f);
    if(ImGui::SplitterBehavior(bar, ImGui::GetID(id), axis, &first, &second, limit, limit))
      ratio = first / total;
    return first;
  }

  void Workspace::move_panel(PanelId index, Region region) {
    panels_[index].region = region;
    show(index);
  }
}
