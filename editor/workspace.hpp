#pragma once
#include "layout_math.hpp"
#include "tabs.hpp"
#include "toolbar.hpp"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <optional>

namespace editor {
  /// @brief Reads a saved `.editor-layout.json`.
  ///
  /// A damaged layout only costs the saved layout, so every failure means "open with the default layout".
  /// @param file Absolute path of the layout file.
  /// @return The parsed JSON object, or nothing when the file is missing, unreadable, malformed or not an object.
  std::optional<nlohmann::json> read_layout_file(const std::filesystem::path &file);

  /// @brief The editor window's three docks (Main, Right, Bottom) and the panels tabbed inside them.
  ///
  /// Panels can be dragged between docks. Two sets of split ratios are kept: one while a primary view (scene viewport
  /// or meshes) fills Main, and one for every other Main panel.
  class Workspace {
  public:
    /// @brief Every panel the editor can show. PanelCount is the number of panels, not a panel.
    enum PanelId { SceneViewportPanel,
#ifndef __EMSCRIPTEN__
                   MeshesPanel,
#endif
                   SpritesPanel, DocumentPanel, UiPanel, AudioPanel, InputPanel, VfxPanel, ImagesPanel, FontsPanel,
                   EntitiesPanel, PrefabsPanel, LayersPanel,
#ifndef __EMSCRIPTEN__
                   LivePanel,
#endif
                   FilesPanel, TilesetsPanel,
#ifndef __EMSCRIPTEN__
                   ToolsPanel,
#endif
                   PanelCount };
    /// @brief The panel whose document Save, Revert, Undo and Redo act on: the panel that last took keyboard focus or
    /// a tab click among the panels that edit files.
    ///
    /// Focusing a panel that only browses or shows things (Project Files, Images, Fonts, Meshes, Live, Tools) keeps
    /// the previous target, so Ctrl+S still saves the document the user was working on.
    /// @return The panel, or PanelCount when its dock no longer shows a file-editing panel.
    PanelId edit_panel() const { return edit_panel_; }
    /// @brief Reports whether a panel edits project files, so it can become edit_panel().
    /// @param index Panel to check.
    /// @return True for the scene viewport, the scene side panels, and the sprite, tileset and document panels.
    static bool edits_files(PanelId index) {
      switch(index) {
        case SceneViewportPanel: case SpritesPanel: case DocumentPanel: case UiPanel: case AudioPanel: case InputPanel:
        case VfxPanel: case EntitiesPanel: case PrefabsPanel: case LayersPanel: case TilesetsPanel: return true;
        default: return false;
      }
    }
    /// @brief Reports whether Main shows a primary view, which uses its own split ratios.
    /// @return True while the scene viewport or meshes panel is the active Main tab.
    bool primary_view() const {
#ifndef __EMSCRIPTEN__
      return active_main_ == SceneViewportPanel || active_main_ == MeshesPanel;
#else
      return false;
#endif
    }

    /// @brief Draws the docks into the remaining window area, and each dock's selected panel through `content`.
    /// @param content Called as `content(PanelId)` inside the selected panel's child window, once per visible dock.
    template<class Draw> void draw(const Draw &content) {
      const bool primary = primary_view();
      const auto pos = ImGui::GetCursorScreenPos();
      const auto size = ImGui::GetContentRegionAvail();
      const float gap = std::max(3.0f, ImGui::GetStyle().ItemSpacing.x * .5f);
      if(size.x < gap + 2 || size.y < gap + 2) return;
      const bool right = right_ && region_open(Right);
      const bool bottom = bottom_ && region_open(Bottom);
      auto &vertical_ratio = primary ? primary_top_ratio_ : top_ratio_;
      auto &horizontal_ratio = primary ? primary_left_ratio_ : left_ratio_;
      const float top = bottom ? split("vertical split", pos, size, ImGuiAxis_Y, gap, vertical_ratio) : size.y;
      const float left = right ? split("horizontal split", pos, {size.x, top}, ImGuiAxis_X, gap, horizontal_ratio) : size.x;
      draw_region(Main, {left, top}, content);
      if(right) {
        ImGui::SetCursorScreenPos({pos.x + left + gap, pos.y});
        draw_region(Right, {size.x - left - gap, top}, content);
      }
      if(bottom) {
        ImGui::SetCursorScreenPos({pos.x, pos.y + top + gap});
        draw_region(Bottom, {size.x, size.y - top - gap}, content);
      }
    }

    /// @brief Draws the View menu items that show or hide the Right and Bottom docks.
    void draw_view_menu();

    /// @brief Opens a panel in its current dock, showing that dock and selecting the panel's tab.
    /// @param index Panel to show.
    /// @param focus Also give the panel keyboard focus on the next frame.
    void show(PanelId index, bool focus = false);

    /// @brief Reports whether a panel's tab is open, in any dock.
    /// @param index Panel to check.
    /// @return True when the panel has an open tab.
    bool is_open(PanelId index) const { return panels_[index].open; }
    /// @brief Serializes the layout saved per project: each panel's open state and dock, dock visibility shared by
    /// every view, and the split ratios.
    /// @return A JSON object that apply_json() accepts.
    nlohmann::json to_json() const;
    /// @brief Applies a layout written by to_json(), key by key.
    ///
    /// Missing keys, unknown panel names and unknown regions are ignored. `active_main` only applies to a panel that
    /// ends up in Main; its tab is selected once on the next draw, after which tab clicks decide.
    /// @param json Saved layout object.
    /// @throws nlohmann::json::exception When a known key holds the wrong JSON type. The layout is then unchanged.
    void apply_json(const nlohmann::json &json);

  private:
    enum Region { Main, Right, Bottom };
    static const char *region_name(Region region) { return region == Main ? "main" : region == Right ? "right" : "bottom"; }
    static std::optional<Region> region_from(const std::string &name);
    bool region_open(Region region) const;

    static float split(const char *id, ImVec2 pos, ImVec2 size, ImGuiAxis axis, float gap, float &ratio);

    void move_panel(PanelId index, Region region);

    template<class Draw> void draw_region(Region region, ImVec2 size, const Draw &content) {
      ImGui::PushID(region);
      if(ImGui::BeginChild("dock", size, ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar) &&
         ImGui::BeginTabBar("panels", ImGuiTabBarFlags_FittingPolicyResizeDown)) {
        auto *bar = GImGui->CurrentTabBar;
        ImGuiID hovered_tab = 0;
        std::optional<PanelId> selected;
        // The tab bar remembers every tab it has seen. Tabs that were closed or moved to another dock must be dropped
        // explicitly, or this bar would keep their slot and order.
        for(int i = 0; i < PanelCount; ++i) {
          const auto &panel = panels_[i];
          if(panel.region != region || !panel.open) ImGui::SetTabItemClosed(panel.name);
        }
        for(int i = 0; i < PanelCount; ++i) {
          auto &panel = panels_[i];
          if(panel.region != region || !panel.open) continue;
          const bool visible = begin_tab(panel.name, &panel.open, panel.select ? ImGuiTabItemFlags_SetSelected : 0);
          panel.select = false;
          const auto id = ImGui::GetItemID();
          if(ImGui::IsItemClicked()) focus(static_cast<PanelId>(i));
          if(ImGui::IsMouseHoveringRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax())) hovered_tab = id;
          if(ImGui::BeginDragDropSource()) {
            ImGui::SetDragDropPayload("EDITOR_PANEL", &i, sizeof(i), ImGuiCond_Once);
            ImGui::TextUnformatted(panel.name);
            ImGui::EndDragDropSource();
          }
          if(visible) {
            if(panel.open) selected = static_cast<PanelId>(i);
            ImGui::EndTabItem();
          }
        }
        const bool add = trailing_add_tab_button("Open or move a panel into this dock");
        // Keep the visual order after adding tabs; only a committed drop reorders them.
        bar->TabsAddedNew = false;
        ImGui::EndTabBar();
        if(add) ImGui::OpenPopup("Add panel");
        if(ImGui::BeginPopup("Add panel")) {
          for(int i = 0; i < PanelCount; ++i) {
            const auto &panel = panels_[i];
            const bool here = panel.open && panel.region == region;
            if(ImGui::MenuItem(panel.name, nullptr, here, !here))
              move_panel(static_cast<PanelId>(i), region);
          }
          ImGui::EndPopup();
        }
        if(ImGui::BeginDragDropTargetCustom(ImGui::GetCurrentWindow()->Rect(), ImGui::GetID("drop"))) {
          if(const auto *payload = ImGui::AcceptDragDropPayload("EDITOR_PANEL")) {
            const auto index = static_cast<PanelId>(*static_cast<const int *>(payload->Data));
            if(panels_[index].region != region) move_panel(index, region);
            else if(hovered_tab && hovered_tab != payload->SourceId) {
              auto *source = ImGui::TabBarFindTabByID(bar, payload->SourceId);
              auto *target = ImGui::TabBarFindTabByID(bar, hovered_tab);
              if(source && target) {
                const int offset = ImGui::TabBarGetTabOrder(bar, target) - ImGui::TabBarGetTabOrder(bar, source);
                ImGui::TabBarQueueReorder(bar, source, offset);
              }
            }
          }
          ImGui::EndDragDropTarget();
        }
        if(edit_panel_ != PanelCount && panels_[edit_panel_].region == region && !panels_[edit_panel_].open)
          edit_panel_ = selected && edits_files(*selected) ? *selected : PanelCount;
        if(selected) {
          if(region == Main) active_main_ = *selected;
          ImGui::PushID(*selected);
          // The content spans the dock's inner width and pads itself, so a scrollbar sits at the dock's edge and the
          // content keeps the same gap from the scrollbar (or right edge) as from the left edge.
          const auto &style = ImGui::GetStyle();
          const float edge = std::max(0.0f, style.WindowPadding.x - style.ChildBorderSize);
          const ImVec2 start = ImGui::GetCursorScreenPos(), available = ImGui::GetContentRegionAvail();
          const ImVec2 content_min(start.x - edge, start.y), content_size(available.x + edge * 2, available.y);
          ImGui::PushClipRect(content_min, {content_min.x + content_size.x, content_min.y + content_size.y}, false);
          ImGui::SetCursorScreenPos(content_min);
          ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {edge, 0.0f});
          const bool content_open = ImGui::BeginChild("content", content_size, ImGuiChildFlags_AlwaysUseWindowPadding);
          ImGui::PopStyleVar();
          if(content_open) {
            if(focus_request_ == selected) {
              ImGui::SetWindowFocus();
              focus_request_.reset();
            }
            if(ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) focus(*selected);
            content(*selected);
          }
          ImGui::EndChild();
          ImGui::PopClipRect();
          // The child reaches into the dock's right padding; that must not make the dock itself scrollable.
          auto &dock_max = ImGui::GetCurrentWindow()->DC.CursorMaxPos.x;
          dock_max = std::min(dock_max, start.x + available.x);
          ImGui::PopID();
        }
      }
      ImGui::EndChild();
      ImGui::PopID();
    }
    struct Panel { const char *name; Region region; bool open = true, select = false; };
    Panel panels_[PanelCount] = {{"Scene Viewport", Main},
#ifndef __EMSCRIPTEN__
                                 {"Meshes", Main, false},
#endif
                                 {"Sprites", Main, false}, {"Documents", Main, false}, {"UI", Main, false}, {"Audio", Main, false},
                                 {"Input", Main, false},
                                 {"VFX", Main, false},
                                 {"Images", Main, false},
                                 {"Fonts", Main, false},
                                 {"Entities", Right}, {"Prefabs", Right, false},
                                 {"Layers", Right, false},
#ifndef __EMSCRIPTEN__
                                 {"Live", Right, false},
#endif
                                 {"Project Files", Bottom}, {"Tilesets", Bottom, false},
#ifndef __EMSCRIPTEN__
                                 {"Tools", Bottom, false},
#endif
                                };
    void focus(PanelId index) { if(edits_files(index)) edit_panel_ = index; }
    PanelId edit_panel_ = SceneViewportPanel;
    std::optional<PanelId> focus_request_;
    float top_ratio_ = .64f, left_ratio_ = .66f;
    PanelId active_main_ = SceneViewportPanel;
    bool right_ = true, bottom_ = true;
    float primary_top_ratio_ = .82f, primary_left_ratio_ = .75f;
  };
}
