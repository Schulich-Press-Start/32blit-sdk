#include "three_d_zone_overlay.hpp"

#include "../libs/game_scene/scene_3d.hpp"
#include "three_d_view_math.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#ifndef __EMSCRIPTEN__
namespace editor {
  namespace {
    // Box corners in the order that visits every edge exactly once: four around the low face,
    // four around the high face, then the four links between them.
    constexpr int corner_signs[8][3] = {
      {-1, -1, -1}, {1, -1, -1}, {1, -1, 1}, {-1, -1, 1},
      {-1, 1, -1}, {1, 1, -1}, {1, 1, 1}, {-1, 1, 1},
    };
    constexpr int box_edges[12][2] = {
      {0, 1}, {1, 2}, {2, 3}, {3, 0},
      {4, 5}, {5, 6}, {6, 7}, {7, 4},
      {0, 4}, {1, 5}, {2, 6}, {3, 7},
    };
    // The doorway face of a portal box: the four corners on its +x side, in ring order.
    constexpr int door_face[4] = {1, 2, 6, 5};

    struct Point { double x, y, z; };
    struct Camera {
      // Camera-space basis and frustum bounds, taken from the view's own Projection so the
      // overlay agrees with every other overlay to the pixel.
      Point position{}, right{}, up{}, forward{};
      double near_plane = 0, far_plane = 0, half_x = 0, half_y = 0, focal = 0;
      ImVec2 top{}, size{};
    };

    Point camera_point(const Camera &camera, const sdk::Vec3D &world) noexcept {
      const Point relative{double(world.x) - camera.position.x, double(world.y) - camera.position.y,
                           double(world.z) - camera.position.z};
      return {relative.x * camera.right.x + relative.y * camera.right.y + relative.z * camera.right.z,
              relative.x * camera.up.x + relative.y * camera.up.y + relative.z * camera.up.z,
              relative.x * camera.forward.x + relative.y * camera.forward.y + relative.z * camera.forward.z};
    }
    Point corner(const Camera &camera, const sdk::ZoneDebug3D &box, int index) noexcept {
      const auto &sign = corner_signs[index];
      return camera_point(camera, {sign[0] < 0 ? box.low.x : box.high.x,
                                   sign[1] < 0 ? box.low.y : box.high.y,
                                   sign[2] < 0 ? box.low.z : box.high.z});
    }
    bool clip_plane(double a, double b, double &first, double &last) {
      if(a < 0 && b < 0) return false;
      if(a < 0) first = std::max(first, a / (a - b));
      else if(b < 0) last = std::min(last, a / (a - b));
      return first <= last;
    }
    // Clip in camera space before perspective division, exactly as the ground grid does, so a
    // box the author is standing inside still draws the edges that cross the near plane and no
    // projected endpoint can be enormous.
    bool clip_segment(const Camera &camera, Point &a, Point &b) {
      double first = 0, last = 1;
      if(!clip_plane(a.z - camera.near_plane, b.z - camera.near_plane, first, last) ||
         !clip_plane(camera.far_plane - a.z, camera.far_plane - b.z, first, last) ||
         !clip_plane(a.z * camera.half_x + a.x, b.z * camera.half_x + b.x, first, last) ||
         !clip_plane(a.z * camera.half_x - a.x, b.z * camera.half_x - b.x, first, last) ||
         !clip_plane(a.z * camera.half_y + a.y, b.z * camera.half_y + b.y, first, last) ||
         !clip_plane(a.z * camera.half_y - a.y, b.z * camera.half_y - b.y, first, last)) return false;
      const Point start = a, delta{b.x - a.x, b.y - a.y, b.z - a.z};
      a = {start.x + delta.x * first, start.y + delta.y * first, start.z + delta.z * first};
      b = {start.x + delta.x * last, start.y + delta.y * last, start.z + delta.z * last};
      a.z = std::clamp(a.z, camera.near_plane, camera.far_plane);
      b.z = std::clamp(b.z, camera.near_plane, camera.far_plane);
      return true;
    }
    bool pixel(const Camera &camera, Point point, ImVec2 &out) {
      const double x = camera.top.x + double(camera.size.x) * .5 + point.x * camera.focal / point.z;
      const double y = camera.top.y + double(camera.size.y) * .5 - point.y * camera.focal / point.z;
      if(!std::isfinite(x) || !std::isfinite(y)) return false;
      out = {static_cast<float>(std::clamp(x, double(camera.top.x), double(camera.top.x) + camera.size.x)),
             static_cast<float>(std::clamp(y, double(camera.top.y), double(camera.top.y) + camera.size.y))};
      return true;
    }
    void legend(ImDrawList *draw, const view3d::Frame &frame, const char *text) {
      const ImVec2 size = ImGui::CalcTextSize(text);
      // The second line at the left, under the game-screen label: the orientation gizmo owns the right corner.
      const ImVec2 start{frame.top.x + 8.f, frame.top.y + 12.f + ImGui::GetTextLineHeightWithSpacing()};
      ImVec4 background = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
      background.w = .80f;
      draw->AddRectFilled({start.x - 4.f, start.y - 2.f}, {start.x + size.x + 4.f, start.y + size.y + 2.f},
                          ImGui::GetColorU32(background), 3.f);
      draw->AddText(start, ImGui::GetColorU32(ImGuiCol_TextDisabled), text);
    }
  }

  void draw_zone_overlay3d(ImDrawList *draw, const view3d::Frame &frame, const sdk::ZoneDebug3D *entries,
                           size_t count, uint32_t selected) {
    if(!draw || !entries || count == 0) return;
    const view3d::Projection projection(frame);
    if(!projection.valid) return;
    Camera camera{
      {double(projection.position.x), double(projection.position.y), double(projection.position.z)},
      {double(projection.right.x), double(projection.right.y), double(projection.right.z)},
      {double(projection.up.x), double(projection.up.y), double(projection.up.z)},
      {double(projection.forward.x), double(projection.forward.y), double(projection.forward.z)},
      double(projection.near_plane), double(projection.far_plane), 0, 0, double(projection.focal),
      frame.top, frame.size,
    };
    camera.half_y = double(frame.size.y) / (2 * camera.focal);
    camera.half_x = camera.half_y * double(frame.size.x) / double(frame.size.y);
    unsigned zones = 0, reached = 0, doors = 0, open = 0;
    for(size_t i = 0; i < count; ++i) {
      if(!entries[i].zone) { ++doors; if(entries[i].active) ++open; continue; }
      ++zones;
      if(entries[i].active) ++reached;
    }
    draw->PushClipRect(frame.top, {frame.top.x + frame.size.x, frame.top.y + frame.size.y}, true);
    for(size_t i = 0; i < count; ++i) {
      const auto &box = entries[i];
      // A submitted room is calm green and a declined one reads as the thing to look at; an
      // open door is yellow and a sealed one red, so the pass's answer is legible at a glance.
      const bool zone = box.zone;
      const bool emphasis = box.document_index == selected;
      const ImVec4 tint = zone ? (box.active ? ImVec4(.36f, .80f, .46f, 1.f) : ImVec4(.92f, .50f, .28f, 1.f))
                               : (box.active ? ImVec4(.95f, .80f, .36f, 1.f) : ImVec4(.92f, .34f, .30f, 1.f));
      ImVec4 color = tint;
      color.w = zone ? (box.active ? .55f : .85f) : .80f;
      if(emphasis) {
        const ImVec4 text = ImGui::GetStyleColorVec4(ImGuiCol_Text);
        color = {text.x * .35f + tint.x * .65f, text.y * .35f + tint.y * .65f,
                 text.z * .35f + tint.z * .65f, std::min(1.f, color.w + .2f)};
      }
      const ImU32 ink = ImGui::GetColorU32(color);
      const float thickness = emphasis ? 2.2f : 1.4f;
      Point corners[8];
      for(int c = 0; c < 8; ++c) corners[c] = corner(camera, box, c);
      for(const auto &edge : box_edges) {
        Point a = corners[edge[0]], b = corners[edge[1]];
        ImVec2 start, end;
        if(clip_segment(camera, a, b) && pixel(camera, a, start) && pixel(camera, b, end))
          draw->AddLine(start, end, ink, thickness);
      }
      // A portal is a doorway rather than a volume, so its front face gets a light fill: a box
      // one unit deep would otherwise be hard to see edge on.
      ImVec2 face[4];
      bool fits = true;
      for(int c = 0; c < 4; ++c) fits = pixel(camera, corners[door_face[c]], face[c]) && fits;
      if(!zone && fits) {
        ImVec4 fill = tint;
        fill.w = emphasis ? .28f : .16f;
        draw->AddQuadFilled(face[0], face[1], face[2], face[3], ImGui::GetColorU32(fill));
      }
    }
    char note[64];
    std::snprintf(note, sizeof(note), "%u/%u rooms in view | %u/%u doors open", reached, zones, open, doors);
    legend(draw, frame, note);
    draw->PopClipRect();
  }
}
#endif
