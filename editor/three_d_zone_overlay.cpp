#include "three_d_zone_overlay.hpp"

#include "../libs/game_scene/scene_3d.hpp"
#include "../libs/three_d/vec3d_math.hpp"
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
      bool flat = false;
      // What sizes on the screen are divided by at a depth.
      double lens(double depth) const noexcept { return flat ? 1 : depth; }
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
         !clip_plane(camera.lens(a.z) * camera.half_x + a.x, camera.lens(b.z) * camera.half_x + b.x, first, last) ||
         !clip_plane(camera.lens(a.z) * camera.half_x - a.x, camera.lens(b.z) * camera.half_x - b.x, first, last) ||
         !clip_plane(camera.lens(a.z) * camera.half_y + a.y, camera.lens(b.z) * camera.half_y + b.y, first, last) ||
         !clip_plane(camera.lens(a.z) * camera.half_y - a.y, camera.lens(b.z) * camera.half_y - b.y, first, last)) return false;
      const Point start = a, delta{b.x - a.x, b.y - a.y, b.z - a.z};
      a = {start.x + delta.x * first, start.y + delta.y * first, start.z + delta.z * first};
      b = {start.x + delta.x * last, start.y + delta.y * last, start.z + delta.z * last};
      a.z = std::clamp(a.z, camera.near_plane, camera.far_plane);
      b.z = std::clamp(b.z, camera.near_plane, camera.far_plane);
      return true;
    }
    bool pixel(const Camera &camera, Point point, ImVec2 &out) {
      const double x = camera.top.x + double(camera.size.x) * .5 + point.x * camera.focal / camera.lens(point.z);
      const double y = camera.top.y + double(camera.size.y) * .5 - point.y * camera.focal / camera.lens(point.z);
      if(!std::isfinite(x) || !std::isfinite(y)) return false;
      out = {static_cast<float>(std::clamp(x, double(camera.top.x), double(camera.top.x) + camera.size.x)),
             static_cast<float>(std::clamp(y, double(camera.top.y), double(camera.top.y) + camera.size.y))};
      return true;
    }
    Camera overlay_camera(const view3d::Frame &frame, const view3d::Projection &projection) {
      Camera camera{
        {double(projection.position.x), double(projection.position.y), double(projection.position.z)},
        {double(projection.right.x), double(projection.right.y), double(projection.right.z)},
        {double(projection.up.x), double(projection.up.y), double(projection.up.z)},
        {double(projection.forward.x), double(projection.forward.y), double(projection.forward.z)},
        double(projection.near_plane), double(projection.far_plane), 0, 0, double(projection.focal),
        frame.top, frame.size, projection.flat,
      };
      camera.half_y = double(frame.size.y) / (2 * camera.focal);
      camera.half_x = camera.half_y * double(frame.size.x) / double(frame.size.y);
      return camera;
    }
    void line(ImDrawList *draw, const Camera &camera, Point a, Point b, ImU32 ink, float thickness) {
      ImVec2 start, end;
      if(clip_segment(camera, a, b) && pixel(camera, a, start) && pixel(camera, b, end)) draw->AddLine(start, end, ink, thickness);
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

  void draw_lines3d(ImDrawList *draw, const view3d::Frame &frame, const view3d::Vec *points, size_t count, ImU32 ink,
                    float thickness) {
    const view3d::Projection projection(frame);
    if(!draw || !count || !projection.valid) return;
    const Camera camera = overlay_camera(frame, projection);
    draw->PushClipRect(frame.top, {frame.top.x + frame.size.x, frame.top.y + frame.size.y}, true);
    for(size_t i = 0; i + 1 < count; i += 2)
      line(draw, camera, camera_point(camera, points[i]), camera_point(camera, points[i + 1]), ink, thickness);
    draw->PopClipRect();
  }

  void draw_spot_cone3d(ImDrawList *draw, const view3d::Frame &frame, const sdk::SpotLight3DValue &light) {
    const view3d::Projection projection(frame);
    sdk::Vec3D axis = light.direction;
    if(!draw || !projection.valid || !sdk::vec3d_normalize(axis) || !(light.range > 0) ||
       !(light.angle >= sdk::min_spot_angle3d && light.angle <= sdk::max_spot_angle3d)) return;
    const Camera camera = overlay_camera(frame, projection);
    const auto side = view3d::unit(view3d::cross(axis, std::fabs(axis.y) < .9f ? view3d::Vec{0, 1, 0} : view3d::Vec{1, 0, 0}));
    const auto other = view3d::cross(axis, side);
    constexpr int segments = 48, spokes = 4;
    constexpr float half_degree = .008726646259971648f, turn = 6.2831853f / segments;
    // A circle where a cone this wide meets the light's range.
    const auto rim = [&](float half_angle, int index) {
      const float ahead = light.range * std::cos(half_angle), wide = light.range * std::sin(half_angle);
      const float across = wide * std::cos(float(index) * turn), over = wide * std::sin(float(index) * turn);
      return camera_point(camera, view3d::add(light.position, view3d::add(view3d::mul(axis, ahead),
        view3d::add(view3d::mul(side, across), view3d::mul(other, over)))));
    };
    const ImU32 ink = ImGui::GetColorU32(ImVec4(1.f, .84f, .42f, .9f)), faint = ImGui::GetColorU32(ImVec4(1.f, .84f, .42f, .4f));
    const float outer = light.angle * half_degree, inner = outer * (1 - std::clamp(light.softness, 0.f, 1.f));
    draw->PushClipRect(frame.top, {frame.top.x + frame.size.x, frame.top.y + frame.size.y}, true);
    for(int i = 0; i < segments; ++i) {
      line(draw, camera, rim(outer, i), rim(outer, i + 1), ink, 1.6f);
      if(inner > 0) line(draw, camera, rim(inner, i), rim(inner, i + 1), faint, 1.2f);
    }
    const Point lamp = camera_point(camera, light.position);
    for(int i = 0; i < spokes; ++i) line(draw, camera, lamp, rim(outer, i * segments / spokes), ink, 1.6f);
    line(draw, camera, lamp, camera_point(camera, view3d::add(light.position, view3d::mul(axis, light.range))), faint, 1.2f);
    draw->PopClipRect();
  }

  void draw_zone_overlay3d(ImDrawList *draw, const view3d::Frame &frame, const sdk::ZoneDebug3D *entries,
                           size_t count, uint32_t selected) {
    if(!draw || !entries || count == 0) return;
    const view3d::Projection projection(frame);
    if(!projection.valid) return;
    const Camera camera = overlay_camera(frame, projection);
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
      for(const auto &edge : box_edges) line(draw, camera, corners[edge[0]], corners[edge[1]], ink, thickness);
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
