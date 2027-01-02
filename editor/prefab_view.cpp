// The Scene Viewport while it shows one prefab alone.
#include "scene_preview_internal.hpp"
#include "project.hpp"
#include "toolbar.hpp"
#ifndef __EMSCRIPTEN__
#include "prefab_scene.hpp"
#endif

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace editor {
  bool ScenePreview::prefab_shown() const {
    return show_prefab_ && selected_prefab_ < scene_.objects().size() && scene_.objects()[selected_prefab_].prefab;
  }

  void ScenePreview::show_prefab(uint32_t prefab) {
    if(!prefab_shown() || selected_prefab_ != prefab) collision_edit_.clear();
    selected_prefab_ = prefab;
    show_prefab_ = true;
  }

  void ScenePreview::show_scene() {
    if(prefab_shown()) collision_edit_.clear();
    show_prefab_ = false;
  }

  void ScenePreview::draw_prefab_view(const Project &project, ImGuiKey frame_key, ImGuiKey pan_key) {
    const std::string name = scene_.objects()[selected_prefab_].key;
    toolbar_next("Back to scene");
    if(compact_button("Back to scene")) {
      show_scene();
      return;
    }
    item_tooltip("Show the scene again. Looking at a prefab does not change it.");
    toolbar_next("Frame");
    const bool frame = compact_button("Frame") || std::exchange(frame_requested_, false);
    item_tooltip("Show the whole prefab (%s)", ImGui::GetKeyName(frame_key));
    toolbar_next(("Prefab: " + name).c_str());
    ImGui::AlignTextToFramePadding();
    ImGui::Text("Prefab: %s", name.c_str());
    const ImVec2 top = ImGui::GetCursorScreenPos(), size = ImGui::GetContentRegionAvail();
#ifndef __EMSCRIPTEN__
    if(three_d() && three_d_context_) draw_prefab_3d(project, frame, frame_key, pan_key);
    else
#endif
      draw_prefab_canvas(project.root(), frame, frame_key, pan_key);
    // A frame and a tag in the picture itself, so that it is never taken for the scene.
    auto &draw = *ImGui::GetWindowDrawList();
    const ImU32 accent = ImGui::GetColorU32(ImGuiCol_CheckMark);
    const ImVec2 bottom{top.x + size.x, top.y + size.y};
    const std::string tag = "Prefab " + name + ", not placed in the scene";
    const ImVec2 text = ImGui::CalcTextSize(tag.c_str());
    const ImVec2 at{std::max(top.x + 8, top.x + (size.x - text.x) * .5f), top.y + 8};
    draw.PushClipRect(top, bottom, true);
    draw.AddRect({top.x + 1, top.y + 1}, {bottom.x - 1, bottom.y - 1}, accent, 0, 0, 3);
    draw.AddRectFilled({at.x - 8, at.y - 4}, {at.x + text.x + 8, at.y + text.y + 4}, ImGui::GetColorU32(ImGuiCol_WindowBg), 4);
    draw.AddRect({at.x - 8, at.y - 4}, {at.x + text.x + 8, at.y + text.y + 4}, accent, 4);
    draw.AddText(at, ImGui::GetColorU32(ImGuiCol_Text), tag.c_str());
    draw.PopClipRect();
  }

  void ScenePreview::draw_prefab_canvas(const fs::path &root, bool frame, ImGuiKey frame_key, ImGuiKey pan_key) {
    const auto &prefab = scene_.objects()[selected_prefab_];
    const ImVec2 size = ImGui::GetContentRegionAvail(), top = ImGui::GetCursorScreenPos();
    if(size.x < 48 || size.y < 48) return;
    const ImVec2 bottom{top.x + size.x, top.y + size.y};
    ImGui::InvisibleButton("prefab canvas", size, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    CanvasView::claim_wheel();
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    sdk::Sprite sprite;
    bool has_sprite = false;
    sdk::SceneError error;
    if(!scene_.decode(prefab, sprite, has_sprite, error)) has_sprite = false;
    const auto cell = has_sprite && sprite.visible ? sprite_cell(root, sprite) : std::nullopt;
    const auto box = box_collider(selected_prefab_);
    const char *reason = nullptr;
    if(!cell) {
      if(!has_sprite) reason = scene_.has_component(prefab, scene_.type_id("Vfx2D")) || scene_.has_component(prefab, scene_.type_id("ParticleEmitter2D"))
        ? "This prefab has an effect but no sprite. The effect plays once the prefab is placed in a scene." : box ? "This prefab has no sprite. Only its collision is shown."
        : "This prefab has no sprite and no collision, so there is nothing to show.";
      else if(!*sprite.asset) reason = "Choose an asset for the Sprite to see it here.";
      else reason = sprite.visible ? "The picture of this sprite cannot be read." : "This sprite is hidden, because its visible field is off.";
    }

    auto &view = prefab_canvas_;
    view.place({top.x + size.x * .5f, top.y + size.y * .5f}, 1);
    frame |= hovered && !ImGui::GetIO().WantTextInput && ImGui::IsKeyPressed(frame_key, false);
    if(frame || !view.fitted() || framed_prefab_ != prefab.key) {
      framed_prefab_ = prefab.key;
      // The entity's own position is always in view.
      double left = 0, up = 0, right = 0, down = 0;
      const auto include = [&](double x, double y, double width, double height) {
        left = std::min(left, x);
        up = std::min(up, y);
        right = std::max(right, x + width);
        down = std::max(down, y + height);
      };
      if(cell) include(sprite.offset_x, sprite.offset_y, cell->region.width, cell->region.height);
      if(box) include(box->offset_x, box->offset_y, box->width, box->height);
      const double scale = std::min(size.x / std::max(right - left, 16.), size.y / std::max(down - up, 16.)) * .6;
      view.fit((left + right) * .5, (up + down) * .5, scale);
    }
    const auto mods = ImGui::GetIO().KeyMods;
    const bool pan_held = pan_key == ImGuiMod_Shift ? (mods & ImGuiMod_Shift) != 0 : pan_key == ImGuiMod_Alt ? (mods & ImGuiMod_Alt) != 0 : ImGui::IsKeyDown(pan_key);
    const ImVec2 mouse = ImGui::GetMousePos();
    const CanvasProjection project = [&](double x, double y) { return view.to_screen(x, y); };
    const bool taken = edit_box_collider(selected_prefab_, {}, project, view.content_x(mouse.x), view.content_y(mouse.y),
                                         hovered && !pan_held && !view.panning());
    view.start_pan_on_click(active && hovered, pan_held);
    if(!taken && active && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) view.start_pan(ImGuiMouseButton_Left);
    if(view.follow_pan(active)) view.pan_by(ImGui::GetIO().MouseDelta);
    view.wheel(hovered && !view.panning() && !box_gizmo_.dragging(), {1.25, .05, 64});

    auto &draw = *ImGui::GetWindowDrawList();
    draw.PushClipRect(top, bottom, true);
    draw.AddRectFilled(top, bottom, ImGui::GetColorU32(ImGuiCol_MenuBarBg));
    // One line for each pixel helps with lining a box up, as soon as they are far enough apart.
    const double zoom = view.scale();
    if(show_grid_ && zoom >= 6) {
      const ImU32 grid = ImGui::GetColorU32(ImGuiCol_Border, .35f);
      for(double x = std::floor(view.content_x(top.x)); view.to_screen(x, 0).x < bottom.x; ++x) draw.AddLine({view.to_screen(x, 0).x, top.y}, {view.to_screen(x, 0).x, bottom.y}, grid);
      for(double y = std::floor(view.content_y(top.y)); view.to_screen(0, y).y < bottom.y; ++y) draw.AddLine({top.x, view.to_screen(0, y).y}, {bottom.x, view.to_screen(0, y).y}, grid);
    }
    if(cell && cell->preview->image.texture) {
      const auto &region = cell->region;
      const float width = float(cell->preview->pixels.width), height = float(cell->preview->pixels.height);
      ImVec2 from{float(region.left) / width, float(region.top) / height}, to{float(region.left + region.width) / width, float(region.top + region.height) / height};
      if(sprite.flip_x) std::swap(from.x, to.x);
      draw.AddImage(reinterpret_cast<ImTextureID>(cell->preview->image.texture.get()), project(sprite.offset_x, sprite.offset_y),
                    project(double(sprite.offset_x) + region.width, double(sprite.offset_y) + region.height), from, to);
    }
    const float stroke = std::max(1.f, ImGui::GetFontSize() / 16);
    draw_box_collider(draw, selected_prefab_, 0, 0, project, stroke, true);
    // The entity's position, which Transform2D sets.
    const ImVec2 origin = project(0, 0);
    for(const auto &[ink, width] : {std::pair{IM_COL32(20, 20, 20, 255), 3.f}, std::pair{IM_COL32(255, 255, 255, 255), 1.f}}) {
      draw.AddLine({origin.x - 7, origin.y}, {origin.x + 8, origin.y}, ink, width * stroke);
      draw.AddLine({origin.x, origin.y - 7}, {origin.x, origin.y + 8}, ink, width * stroke);
    }
    draw.PopClipRect();
    viewport_notices(top, bottom, {{reason ? reason : "", false}, {notice_, true}});
  }
}
