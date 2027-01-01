#pragma once

#include "project.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <exception>
#include <string>
#include <utility>
#include <vector>

namespace editor {
  /// @brief File > Collision Categories: names the project's 32 collision categories in blit-project.json.
  ///
  /// Rows can be added, renamed, removed and reordered. Colliders store category numbers, so the dialog warns
  /// when a remove or reorder makes existing numbers show other names.
  class CollisionCategoriesDialog {
  public:
    /// @brief Asks the next draw() to open the dialog with the project's saved names.
    /// @param project The open project.
    void open(const Project &project) {
      names_ = project.collision_categories();
      renumbered_ = false;
      error_.clear();
      opening_ = true;
    }

    /// @brief Draws the dialog when open. Call once per frame inside the main window.
    /// @param project The open project, saved to on Save.
    /// @return True on the frame the names were saved to blit-project.json.
    bool draw(Project &project) {
      constexpr const char *title = "Collision Categories";
      if(std::exchange(opening_, false)) ImGui::OpenPopup(title);
      ImGui::SetNextWindowSizeConstraints(ImVec2(ImGui::GetFontSize() * 30, 0), ImVec2(FLT_MAX, FLT_MAX));
      if(!ImGui::BeginPopupModal(title, nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return false;
      ImGui::TextUnformatted("Each BoxCollider2D or Collider3D stores a category number from 0 to 31.");
      ImGui::TextDisabled("Names appear in the inspector's category and mask fields.");
      const float row_height = ImGui::GetFrameHeightWithSpacing();
      const float rows = static_cast<float>(std::clamp<size_t>(names_.size(), 1, 12));
      const auto &style = ImGui::GetStyle();
      ImGui::BeginChild("##categories", ImVec2(ImGui::GetFontSize() * 28, rows * row_height - style.ItemSpacing.y + style.WindowPadding.y * 2),
                        ImGuiChildFlags_Borders);
      if(names_.empty()) ImGui::TextDisabled("No named categories. Colliders show category numbers.");
      // Row actions apply after the loop, so the list is not changed while it is drawn.
      enum class Action { None, Up, Down, Remove } action = Action::None;
      size_t target = 0;
      for(size_t i = 0; i < names_.size(); ++i) {
        ImGui::PushID(static_cast<int>(i));
        ImGui::AlignTextToFramePadding();
        ImGui::Text("%2zu", i);
        ImGui::SameLine();
        const float buttons = ImGui::GetFrameHeight() * 2 + compact_square_size() + ImGui::GetStyle().ItemSpacing.x * 3;
        ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 6, ImGui::GetContentRegionAvail().x - buttons));
        if(focus_ == i) {
          ImGui::SetKeyboardFocusHere();
          focus_ = SIZE_MAX;
        }
        ImGui::InputTextWithHint("##name", "Name", &names_[i]);
        ImGui::SameLine();
        ImGui::BeginDisabled(i == 0);
        if(ImGui::ArrowButton("##up", ImGuiDir_Up)) { action = Action::Up; target = i; }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Move up: swaps this category's number with the one above.");
        ImGui::SameLine();
        ImGui::BeginDisabled(i + 1 == names_.size());
        if(ImGui::ArrowButton("##down", ImGuiDir_Down)) { action = Action::Down; target = i; }
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("Move down: swaps this category's number with the one below.");
        ImGui::SameLine();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (ImGui::GetFrameHeight() - compact_square_size()) * 0.5f);
        if(remove_button("##remove")) { action = Action::Remove; target = i; }
        ImGui::SetItemTooltip(i + 1 == names_.size() ? "Remove this category." :
                              "Remove this category; the categories after it move up one number.");
        ImGui::PopID();
      }
      ImGui::EndChild();
      switch(action) {
        case Action::Up: std::swap(names_[target - 1], names_[target]); renumbered_ = true; break;
        case Action::Down: std::swap(names_[target], names_[target + 1]); renumbered_ = true; break;
        case Action::Remove: names_.erase(names_.begin() + static_cast<std::ptrdiff_t>(target)); renumbered_ = true; break;
        case Action::None: break;
      }
      ImGui::BeginDisabled(names_.size() >= max_collision_categories);
      if(ImGui::Button("Add Category")) {
        focus_ = names_.size();
        names_.emplace_back();
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      ImGui::TextDisabled("%zu of 32", names_.size());
      if(renumbered_) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.75f, 0.3f, 1.0f));
        ImGui::TextWrapped("Colliders store the category number, not its name. After removing or reordering, existing "
                           "colliders keep their number and so show a different name. Check their category and mask.");
        ImGui::PopStyleColor();
      }
      const auto problem = collision_categories_error(names_);
      if(!problem.empty()) ImGui::TextDisabled("%s", problem.c_str());
      if(!error_.empty()) ImGui::TextWrapped("%s", error_.c_str());
      ImGui::Separator();
      bool saved = false;
      ImGui::BeginDisabled(!problem.empty() || names_ == project.collision_categories());
      if(ImGui::Button("Save")) {
        try {
          project.set_collision_categories(names_);
          saved = true;
          ImGui::CloseCurrentPopup();
        } catch(const std::exception &failure) { error_ = failure.what(); }
      }
      ImGui::EndDisabled();
      ImGui::SameLine();
      if(ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
      ImGui::SameLine();
      ImGui::TextDisabled("Saved to blit-project.json");
      ImGui::EndPopup();
      return saved;
    }

  private:
    std::vector<std::string> names_;
    std::string error_;
    size_t focus_ = SIZE_MAX;
    bool renumbered_ = false, opening_ = false;
  };
}
