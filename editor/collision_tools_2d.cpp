#include "scene_preview.hpp"
#include "toolbar.hpp"
#ifndef __EMSCRIPTEN__
#include "collision_tools_3d.hpp"
#endif

#include <imgui.h>

namespace editor {
  std::optional<sdk::BoxCollider2D> ScenePreview::box_collider(uint32_t object) const {
    sdk::BoxCollider2D box;
    bool present = false;
    sdk::SceneError error;
    if(!scene_.decode(scene_.objects()[object], box, present, error) || !present || !(box.width > 0) || !(box.height > 0)) return std::nullopt;
    return box;
  }

  void ScenePreview::draw_box_collider(ImDrawList &draw, uint32_t object, double x, double y, const CanvasProjection &project,
                                       float stroke) const {
    const auto box = box_collider(object);
    if(!box) return;
    const double left = x + box->offset_x, top = y + box->offset_y, right = left + box->width, bottom = top + box->height;
    const ImVec2 points[]{project(left, top), project(right, top), project(right, bottom), project(left, bottom)};
    const bool selected = object == selected_;
    draw.AddPolyline(points, 4, IM_COL32(0, 0, 0, selected ? 255 : 110), ImDrawFlags_Closed, (selected ? 4 : 3) * stroke);
    draw.AddPolyline(points, 4, IM_COL32(233, 151, 55, selected ? 255 : 190), ImDrawFlags_Closed, (selected ? 2 : 1) * stroke);
  }

  void ScenePreview::draw_collision_notes(uint32_t object, std::string_view component) {
    if(component == "BoxCollider2D") {
      sdk::BoxCollider2D box;
      sdk::Transform2D position;
      bool present = false, placed = false;
      sdk::SceneError error;
      const auto &entity = scene_.objects()[object];
      if(!scene_.decode(entity, box, present, error) || !scene_.decode(entity, position, placed, error)) return;
      if(!(box.width > 0) || !(box.height > 0)) wrapped_hint("This box is off, because its width or height is 0.");
      if(position.rotation != 0) wrapped_hint("The game does not turn this box with the entity.");
      return;
    }
#ifndef __EMSCRIPTEN__
    if(!collision_3d_ || object != selected_) return;
    for(const auto &note : collision_3d_->notes(component)) wrapped_hint("%s", note.c_str());
#endif
  }
}
