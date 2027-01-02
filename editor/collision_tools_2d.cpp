#include "scene_preview_internal.hpp"
#include "component_draft.hpp"
#include "toolbar.hpp"
#ifndef __EMSCRIPTEN__
#include "collision_tools_3d.hpp"
#endif

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace editor {
  std::optional<sdk::BoxCollider2D> ScenePreview::box_collider(uint32_t object) const {
    sdk::BoxCollider2D box;
    bool present = false;
    sdk::SceneError error;
    if(!scene_.decode(scene_.objects()[object], box, present, error) || !present || !(box.width > 0) || !(box.height > 0)) return std::nullopt;
    return box;
  }

  void ScenePreview::draw_box_collider(ImDrawList &draw, uint32_t object, double x, double y, const CanvasProjection &project,
                                       float stroke, bool selected) const {
    auto box = box_collider(object);
    if(!box) return;
    const bool editing = edits_collision(object, "BoxCollider2D");
    if(editing && box_gizmo_.dragging()) box = box_gizmo_.preview();
    const double left = x + box->offset_x, top = y + box->offset_y, right = left + box->width, bottom = top + box->height;
    const ImVec2 points[]{project(left, top), project(right, top), project(right, bottom), project(left, bottom)};
    draw.AddPolyline(points, 4, IM_COL32(0, 0, 0, selected ? 255 : 110), ImDrawFlags_Closed, (selected ? 4 : 3) * stroke);
    draw.AddPolyline(points, 4, IM_COL32(233, 151, 55, selected ? 255 : 190), ImDrawFlags_Closed, (selected ? 2 : 1) * stroke);
    if(!editing) return;
    // Handles of a small box shrink, so that they do not cover it.
    const float shortest = std::min(std::hypot(points[1].x - points[0].x, points[1].y - points[0].y),
                                    std::hypot(points[3].x - points[0].x, points[3].y - points[0].y));
    const float largest = std::max(1.f, shortest * .1f);
    for(const auto handle : BoxGizmo2D::handles) {
      const ImVec2 at = project(left + box->width * (handle.x + 1) * .5, top + box->height * (handle.y + 1) * .5);
      const auto held = box_gizmo_.handle();
      const bool lit = (box_gizmo_.hovered() || box_gizmo_.dragging()) && handle.x == held.x && handle.y == held.y;
      const float size = std::min((lit ? 3.5f : 2.5f) * stroke + 1, lit ? largest + 1 : largest);
      draw.AddRectFilled({at.x - size - stroke, at.y - size - stroke}, {at.x + size + stroke, at.y + size + stroke}, IM_COL32(20, 20, 20, 255));
      draw.AddRectFilled({at.x - size, at.y - size}, {at.x + size, at.y + size}, lit ? IM_COL32(255, 225, 90, 255) : IM_COL32(255, 255, 255, 255));
    }
    if(!box_gizmo_.dragging()) return;
    char text[96];
    std::snprintf(text, sizeof(text), "%g x %g at %g, %g", double(box->width), double(box->height), double(box->offset_x), double(box->offset_y));
    const ImVec2 at{points[3].x, points[3].y + 8 * stroke}, size = ImGui::CalcTextSize(text);
    draw.AddRectFilled({at.x - 4, at.y - 2}, {at.x + size.x + 4, at.y + size.y + 2}, IM_COL32(20, 20, 20, 220), 3);
    draw.AddText(at, IM_COL32(255, 225, 90, 255), text);
  }

  bool ScenePreview::edits_collision(uint32_t object, std::string_view component) const {
    return object == collision_target() && collision_edit_ == component;
  }

  bool ScenePreview::edit_box_collider(uint32_t object, ImVec2 origin, const CanvasProjection &project, double x, double y, bool hovered) {
    const auto &io = ImGui::GetIO();
    std::optional<sdk::BoxCollider2D> box;
    if(collision_edit_ == "BoxCollider2D" && object < scene_.objects().size() && writable_ && scene_.objects()[object].source == 0) box = box_collider(object);
    if(!box) collision_edit_.clear();
    BoxGizmo2D::Input input;
    input.mouse = io.MousePos;
    input.x = x;
    input.y = y;
    input.down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    input.pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    input.released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    input.both = io.KeyCtrl;
    input.cancel = io.AppFocusLost || ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    input.hovered = hovered;
    const auto result = box_gizmo_.update(object, revision_, box, origin.x, origin.y, project, input);
    if(result.committed) write_box_collider(object, box_gizmo_.start(), box_gizmo_.preview());
    else if(hovered && !result.cancelled && !io.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) collision_edit_.clear();
    if(result.captured) {
      const auto handle = box_gizmo_.handle();
      ImGui::SetMouseCursor(!handle.x && !handle.y ? ImGuiMouseCursor_ResizeAll : !handle.y ? ImGuiMouseCursor_ResizeEW : !handle.x ? ImGuiMouseCursor_ResizeNS
                            : handle.x == handle.y ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW);
    }
    return result.captured;
  }

  std::optional<ScenePreview::SpriteCell> ScenePreview::sprite_cell(const fs::path &root, const sdk::Sprite &sprite) {
    if(!*sprite.asset || !(sprite.clip_bottom >= 0 && sprite.clip_bottom < 1)) return std::nullopt;
    const auto &preview = sprite_preview(root, sprite.asset);
    const auto &descriptor = preview.descriptor;
    const auto clip = *sprite.clip ? descriptor.clips.find(sprite.clip) : descriptor.clips.begin();
    if(preview.descriptor_error || !preview.pixels.pixels || (*sprite.clip && clip == descriptor.clips.end())) return std::nullopt;
    const int width = int(descriptor.frame_width), height = int(descriptor.frame_height);
    const int columns = preview.pixels.width / width, rows = preview.pixels.height / height;
    const unsigned cell = clip == descriptor.clips.end() || clip->second.frames.empty() ? 0 : clip->second.frames.front().cell;
    if(columns <= 0 || cell >= unsigned(columns) * unsigned(rows)) return std::nullopt;
    const int shown = height - int(std::floor(double(height) * double(sprite.clip_bottom)));
    return SpriteCell{&preview, {int(cell) % columns * width, int(cell) / columns * height, width, shown}};
  }

  std::string ScenePreview::fit_box_collider(const fs::path &root, uint32_t object, bool whole_frame, sdk::BoxCollider2D &box) {
    sdk::Sprite sprite;
    bool present = false;
    sdk::SceneError error;
    if(!scene_.decode(scene_.objects()[object], sprite, present, error) || !present || !*sprite.asset) return "Add a Sprite to this entity to fit the box to it.";
    if(const auto *map = tiles().map(); map && map->projection.kind != blit::MapProjectionKind::Orthogonal)
      return "Fitting needs a map with square or rectangular tiles.";
    const auto cell = sprite_cell(root, sprite);
    if(!cell) return "The picture of this sprite cannot be read.";
    const auto pixels = whole_frame ? PixelBox{0, 0, cell->region.width, cell->region.height}
                                    : visible_pixels(cell->preview->pixels.pixels.get(), cell->preview->pixels.width, cell->region);
    if(!pixels) return "The first frame of this sprite is empty.";
    fit_box(sprite, cell->region.width, *pixels, box);
    return {};
  }

  bool ScenePreview::write_box_collider(uint32_t object, const sdk::BoxCollider2D &before, const sdk::BoxCollider2D &after) {
    ComponentDraft<sdk::BoxCollider2D> draft;
    draft.refresh(before);
    draft.value = after;
    const auto changes = draft.changes();
    const auto id = scene_.type_id("BoxCollider2D");
    if(changes.empty() || id == UINT16_MAX) return false;
    return edit([&](auto &error) {
      const auto &type = *scene_.type(id);
      for(const auto &[name, value] : changes) {
        const auto *field = sdk::find_field(type, name.c_str());
        const std::string_view text = value;
        if(!field || !scene_.edit_field(object, id, uint8_t(field - type.fields), &text, error)) return false;
      }
      return true;
    });
  }

  bool ScenePreview::draw_collision_tools(const fs::path &root, uint32_t object, const sdk::ComponentInfo &type) {
    const std::string_view name = type.name;
    const bool flat = name == "BoxCollider2D", fits_mesh = name == "Collider3D" || name == "CharacterController3D";
    if(!flat && !fits_mesh && name != "TriggerVolume3D") return false;
#ifdef __EMSCRIPTEN__
    if(!flat) return false;
#else
    if(!flat && !three_d_context_) return false;
#endif
    bool edited = false;
    if(writable_ && scene_.objects()[object].source == 0) {
      std::string problem;
      const bool editing = edits_collision(object, name);
      if(mode_button("Edit collision", editing)) {
        // The handles belong to what the view shows, so it follows the panel the button is in.
        scene_.objects()[object].prefab ? show_prefab(object) : show_scene();
        collision_edit_ = editing ? "" : std::string(name);
      }
      item_tooltip("%s", flat ? "Drag the box and its edges in the view, in whole pixels. Ctrl moves both sides, Esc cancels."
                              : "Show handles in the view instead of the transform gizmo. Shift snaps, Esc cancels.");
      if(flat || fits_mesh) toolbar_next(flat ? "Fit to sprite" : "Fit to model");
      if(flat) {
        sdk::BoxCollider2D before;
        bool present = false;
        sdk::SceneError error;
        if(!scene_.decode(scene_.objects()[object], before, present, error)) return false;
        auto pixels = before, frame = before;
        problem = fit_box_collider(root, object, false, pixels);
        const auto frame_problem = fit_box_collider(root, object, true, frame);
        ImGui::BeginDisabled(!problem.empty());
        if(compact_button("Fit to sprite")) edited = write_box_collider(object, before, pixels);
        item_tooltip("%s", problem.empty() ? "Put the box around the visible pixels of the sprite's first frame." : problem.c_str());
        ImGui::EndDisabled();
        toolbar_next("Fit to frame");
        ImGui::BeginDisabled(!frame_problem.empty());
        if(compact_button("Fit to frame")) edited |= write_box_collider(object, before, frame);
        item_tooltip("%s", frame_problem.empty() ? "Put the box around the whole sprite frame, with its transparent border." : frame_problem.c_str());
        ImGui::EndDisabled();
      }
#ifndef __EMSCRIPTEN__
      else if(fits_mesh) {
        problem = fit_collision_3d(root, object, name, false);
        ImGui::BeginDisabled(!problem.empty());
        if(compact_button("Fit to model")) {
          problem = fit_collision_3d(root, object, name, true);
          edited = true;
        }
        item_tooltip("%s", !problem.empty() ? problem.c_str() : name == "Collider3D" ? "Set the size and offset from the entity's mesh, for the chosen shape."
                                                                                     : "Set the radius and height from the entity's mesh.");
        ImGui::EndDisabled();
      }
#endif
      if(edited) return true;
    }
    draw_collision_notes(object, name);
    return false;
  }

  void ScenePreview::draw_collision_notes(uint32_t object, std::string_view component) const {
    if(component != "BoxCollider2D") {
#ifndef __EMSCRIPTEN__
      // The view works the notes out with the outline, for the object it shows.
      if(collision_3d_ && object == collision_target()) for(const auto &note : collision_3d_->notes(component)) wrapped_hint("%s", note.c_str());
#endif
      return;
    }
    sdk::BoxCollider2D box;
    sdk::Transform2D position;
    bool present = false, placed = false;
    sdk::SceneError error;
    const auto &entity = scene_.objects()[object];
    if(!scene_.decode(entity, box, present, error) || !scene_.decode(entity, position, placed, error)) return;
    if(!(box.width > 0) || !(box.height > 0)) wrapped_hint("This box is off: its width or height is 0.");
    else if(position.rotation != 0) wrapped_hint("A box does not turn with its entity.");
  }
}
