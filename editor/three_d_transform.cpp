#include "three_d_transform.hpp"
#ifndef __EMSCRIPTEN__
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace editor {
  namespace {
    using namespace view3d;
    constexpr Vec axes[3]{{1,0,0},{0,1,0},{0,0,1}};
    constexpr float handle_pixels = 52;
    constexpr float minimum_scale = .0001f;

    bool finite(Vec value) noexcept {
      return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    }
    bool same(const sdk::Transform3D &a, const sdk::Transform3D &b) noexcept {
      return a.x == b.x && a.y == b.y && a.z == b.z &&
        a.rotation_x == b.rotation_x && a.rotation_y == b.rotation_y &&
        a.rotation_z == b.rotation_z && a.rotation_w == b.rotation_w &&
        a.scale_x == b.scale_x && a.scale_y == b.scale_y && a.scale_z == b.scale_z;
    }
    struct Projection {
      Vec forward{}, right{}, up{}, position{};
      ImVec2 center{};
      float focal = 0, near_plane = 0, far_plane = 0, limit = 0;
      bool valid = false;
      explicit Projection(const Frame &frame) noexcept {
        const auto &camera = frame.camera;
        if(!finite(camera.position) || !finite(camera.target) || !finite(camera.up) ||
           !std::isfinite(frame.top.x) || !std::isfinite(frame.top.y) ||
           !std::isfinite(frame.size.x) || !std::isfinite(frame.size.y) ||
           frame.size.x < 48 || frame.size.y < 48 ||
           !std::isfinite(camera.fov_degrees) || camera.fov_degrees < 1 || camera.fov_degrees > 179 ||
           !std::isfinite(camera.near_plane) || !std::isfinite(camera.far_plane) ||
           camera.near_plane <= 0 || camera.far_plane <= camera.near_plane) return;
        forward = unit(sub(camera.target,camera.position));
        right = unit(cross(forward,camera.up));
        up = cross(right,forward);
        if(dot(forward,forward) < .5f || dot(right,right) < .5f) return;
        position = camera.position;
        center = {frame.top.x + frame.size.x * .5f,frame.top.y + frame.size.y * .5f};
        focal = frame.size.y / (2 * std::tan(camera.fov_degrees * .008726646259971648f));
        near_plane = camera.near_plane;
        far_plane = camera.far_plane;
        limit = std::max(4096.f,std::max(frame.size.x,frame.size.y)) * 4;
        valid = std::isfinite(focal) && focal > 0 && std::isfinite(limit) &&
                std::isfinite(center.x) && std::isfinite(center.y);
      }
      bool project(Vec point, ImVec2 &out) const noexcept {
        const Vec relative = sub(point,position);
        const float depth = dot(relative,forward);
        if(!std::isfinite(depth) || depth < near_plane || depth > far_plane) return false;
        const float x = dot(relative,right) * focal / depth;
        const float y = -dot(relative,up) * focal / depth;
        if(!std::isfinite(x) || !std::isfinite(y) || std::fabs(x) > limit || std::fabs(y) > limit) return false;
        out = {center.x+x,center.y+y};
        return std::isfinite(out.x) && std::isfinite(out.y);
      }
    };

    // A camera-facing plane containing the chosen axis. The near-parallel axis
    // and grazing rays are disabled, not replaced with a discontinuous fallback.
    bool coordinate(const LinearGizmo3D &gizmo, ImVec2 mouse, double &out) noexcept {
      if(!std::isfinite(mouse.x) || !std::isfinite(mouse.y)) return false;
      const Vec ray = unit(add(gizmo.forward,add(
        mul(gizmo.right,(mouse.x-gizmo.projection_center.x)/gizmo.focal),
        mul(gizmo.up,(gizmo.projection_center.y-mouse.y)/gizmo.focal))));
      const double denominator = double(ray.x)*gizmo.plane_normal.x +
        double(ray.y)*gizmo.plane_normal.y + double(ray.z)*gizmo.plane_normal.z;
      if(!std::isfinite(denominator) || std::fabs(denominator) < .08) return false;
      const double x = double(gizmo.pivot.x)-gizmo.camera_position.x;
      const double y = double(gizmo.pivot.y)-gizmo.camera_position.y;
      const double z = double(gizmo.pivot.z)-gizmo.camera_position.z;
      const double distance = (x*gizmo.plane_normal.x+y*gizmo.plane_normal.y+z*gizmo.plane_normal.z)/denominator;
      const double depth = distance * dot(ray,gizmo.forward);
      if(!std::isfinite(distance) || distance <= 0 || depth < gizmo.near_plane || depth > gizmo.far_plane) return false;
      out = (ray.x*distance-x)*gizmo.direction.x +
            (ray.y*distance-y)*gizmo.direction.y +
            (ray.z*distance-z)*gizmo.direction.z;
      return std::isfinite(out);
    }

    RotationResult3D cancel(LinearGizmo3D &gizmo, bool down) noexcept {
      RotationResult3D result;
      result.transform = gizmo.start;
      result.cancelled = result.captured = true;
      gizmo.preview = gizmo.start;
      gizmo.axis = -1;
      gizmo.suppress_until_release = down;
      return result;
    }

    float distance_squared(ImVec2 mouse, ImVec2 center, ImVec2 end) noexcept {
      const float x = end.x-center.x, y = end.y-center.y;
      const float squared = x*x+y*y;
      // Leave a hole around the pivot for selection and the uniform scale box.
      const float start = 12 / std::sqrt(squared);
      const float along = std::clamp(((mouse.x-center.x)*x+(mouse.y-center.y)*y)/squared,start,1.f);
      const float dx = mouse.x-center.x-along*x, dy = mouse.y-center.y-along*y;
      return dx*dx+dy*dy;
    }

    bool compose(const LinearGizmo3D &gizmo, double &amount, sdk::Transform3D &out) noexcept {
      if(!std::isfinite(amount)) return false;
      out = gizmo.start;
      if(gizmo.mode == LinearGizmoMode3D::Move) {
        if(amount == 0) return true;
        if(std::fabs(amount) > std::numeric_limits<float>::max()) return false;
        const Vec local_delta = sdk::affine3d_vector(gizmo.inverse_parent,mul(gizmo.direction,float(amount)));
        out.x += local_delta.x; out.y += local_delta.y; out.z += local_delta.z;
      } else {
        if(amount == 1) return true;
        const float scales[3]{out.scale_x,out.scale_y,out.scale_z};
        const float smallest = gizmo.axis == 3 ? std::min(scales[0],std::min(scales[1],scales[2])) : scales[gizmo.axis];
        amount = std::max(amount,double(minimum_scale)/smallest);
        float *components[3]{&out.scale_x,&out.scale_y,&out.scale_z};
        for(int axis = 0; axis < 3; ++axis) {
          if(gizmo.axis != 3 && gizmo.axis != axis) continue;
          const double value = double(scales[axis])*amount;
          if(!std::isfinite(value) || value > std::numeric_limits<float>::max()) return false;
          *components[axis] = std::max(minimum_scale,float(value));
        }
      }
      return sdk::validate_transform3d(out) == nullptr;
    }

    ImU32 color(int axis, bool emphasized) {
      static const ImVec4 colors[4]{{.95f,.29f,.25f,1},{.30f,.83f,.40f,1},{.29f,.57f,1,1},{.95f,.95f,.95f,1}};
      ImVec4 value = colors[axis];
      value.w = ImGui::GetStyle().Alpha * (emphasized ? 1.f : .85f);
      return ImGui::ColorConvertFloat4ToU32(value);
    }
  }

  bool local_transform_for_world_pose(const sdk::Affine3D &world,const sdk::Affine3D &parent_world,
                                      sdk::Transform3D &output) noexcept {
    sdk::Affine3D inverse;
    if(!sdk::affine3d_inverse(parent_world,inverse)) return false;
    const auto local=sdk::affine3d_multiply(inverse,world);
    sdk::Transform3DValue value;
    if(!sdk::affine3d_to_trs(local,value)) return false;
    sdk::Transform3D candidate;
    candidate.x=value.position.x;candidate.y=value.position.y;candidate.z=value.position.z;
    candidate.rotation_x=value.rotation_x;candidate.rotation_y=value.rotation_y;
    candidate.rotation_z=value.rotation_z;candidate.rotation_w=value.rotation_w;
    candidate.scale_x=value.scale.x;candidate.scale_y=value.scale.y;candidate.scale_z=value.scale.z;
    if(sdk::validate_transform3d(candidate)) return false;
    output=candidate;
    return true;
  }


  RotationResult3D update_linear3d(const Frame &frame, uint32_t object,
                                 const sdk::Transform3D &transform, const sdk::Affine3D &parent_world,
                                 LinearGizmoMode3D mode, const LinearGizmoInput3D &input, LinearGizmo3D &gizmo) {
    RotationResult3D result;
    result.transform = transform;
    gizmo.visible.fill(false);
    gizmo.center_visible = false;
    gizmo.hovered_axis = -1;
    const Projection projection(frame);
    const bool dragging = gizmo.axis >= 0 && gizmo.axis <= 3;
    if(dragging && (!input.enabled || !input.focused || input.cancel || !projection.valid ||
                   object == sdk::scene_end || object != gizmo.object || mode != gizmo.mode ||
                   parent_world.m != gizmo.parent_world.m ||
                   (!same(transform,gizmo.start) && !same(transform,gizmo.preview)))) return cancel(gizmo,input.down);
    if(gizmo.suppress_until_release) {
      result.captured = true;
      if(!input.down) gizmo.suppress_until_release = false;
      return result;
    }
    if(!input.enabled || !input.focused || !projection.valid || object == sdk::scene_end) return result;

    if(dragging) {
      result.captured = true;
      double amount = gizmo.applied;
      bool measured = false;
      if(gizmo.axis == 3) {
        amount = 1 + ((double(input.mouse.x)-gizmo.start_mouse.x)-(double(input.mouse.y)-gizmo.start_mouse.y)) /
          (handle_pixels * std::sqrt(2.));
        measured = std::isfinite(amount);
      } else {
        double along = 0;
        measured = coordinate(gizmo,input.mouse,along);
        if(measured) {
          amount = along-gizmo.start_coordinate;
          if(mode == LinearGizmoMode3D::Scale) amount = 1 + amount/gizmo.radius;
        }
      }
      if(measured) {
        if(input.shift) {
          const double step = mode == LinearGizmoMode3D::Move ? .25 : .1;
          amount = std::round(amount/step)*step;
        }
        sdk::Transform3D preview;
        if(compose(gizmo,amount,preview)) {
          gizmo.applied = amount;
          if(!same(preview,gizmo.preview)) { gizmo.preview = preview; result.changed = true; }
        }
      }
      result.transform = gizmo.preview;
      if(!input.down) {
        if(!input.released) return cancel(gizmo,false);
        result.committed = true;
        gizmo.axis = -1;
      }
    }

    const sdk::Transform3D &pose = dragging ? gizmo.preview : transform;
    sdk::Affine3D inverse;
    if(sdk::validate_transform3d(pose) || (!dragging && !sdk::affine3d_inverse(parent_world,inverse)))
      return dragging && !result.committed ? cancel(gizmo,input.down) : result;
    const Vec pivot = sdk::affine3d_point(parent_world,{pose.x,pose.y,pose.z});
    sdk::Affine3D world;
    if(mode == LinearGizmoMode3D::Scale) {
      sdk::Transform3DValue value;
      if(sdk::to_transform3d_value(pose,value)) return dragging && !result.committed ? cancel(gizmo,input.down) : result;
      world = sdk::affine3d_multiply(parent_world,sdk::affine3d(value));
    }
    if(!projection.project(pivot,gizmo.center)) return result;
    const float depth = dot(sub(pivot,projection.position),projection.forward);
    const float radius = handle_pixels*depth/projection.focal;
    if(!std::isfinite(radius) || radius <= 0) return result;
    Vec directions[3]{};
    for(int axis = 0; axis < 3; ++axis) {
      directions[axis] = mode == LinearGizmoMode3D::Move ? axes[axis] : unit(sdk::affine3d_vector(world,axes[axis]));
      const Vec direction = directions[axis];
      const Vec sideways = cross(direction,projection.forward);
      if(!finite(direction) || dot(direction,direction) < .5f ||
         dot(sideways,sideways) < .09f) continue;
      if(!projection.project(add(pivot,mul(direction,radius)),gizmo.handles[axis])) continue;
      const float x = gizmo.handles[axis].x-gizmo.center.x, y = gizmo.handles[axis].y-gizmo.center.y;
      const float squared = x*x+y*y;
      gizmo.visible[axis] = squared >= 16*16 && squared <= 80*80;
    }
    gizmo.center_visible = mode == LinearGizmoMode3D::Scale;
    if(!dragging && !result.captured && input.hovered && std::isfinite(input.mouse.x) && std::isfinite(input.mouse.y)) {
      float closest = 7*7;
      for(int axis = 0; axis < 3; ++axis) {
        if(!gizmo.visible[axis]) continue;
        const float distance = distance_squared(input.mouse,gizmo.center,gizmo.handles[axis]);
        if(distance < closest) { closest = distance; gizmo.hovered_axis = axis; }
      }
      if(gizmo.center_visible && std::fabs(input.mouse.x-gizmo.center.x) <= 7 &&
         std::fabs(input.mouse.y-gizmo.center.y) <= 7) gizmo.hovered_axis = 3;
      if(gizmo.hovered_axis >= 0 && input.pressed && input.down && input.allow_begin) {
        const int axis = gizmo.hovered_axis;
        gizmo.pivot = pivot;
        gizmo.direction = axis == 3 ? Vec{} : directions[axis];
        gizmo.plane_normal = unit(sub(projection.forward,mul(gizmo.direction,dot(projection.forward,gizmo.direction))));
        gizmo.camera_position = projection.position;
        gizmo.forward = projection.forward; gizmo.right = projection.right; gizmo.up = projection.up;
        gizmo.projection_center = projection.center;
        gizmo.focal = projection.focal; gizmo.near_plane = projection.near_plane; gizmo.far_plane = projection.far_plane;
        double start = 0;
        if(axis == 3 || coordinate(gizmo,input.mouse,start)) {
          gizmo.axis = axis; gizmo.object = object; gizmo.mode = mode;
          gizmo.start = gizmo.preview = transform;
          gizmo.parent_world = parent_world; gizmo.inverse_parent = inverse;
          gizmo.start_mouse = input.mouse; gizmo.start_coordinate = start; gizmo.radius = radius;
          gizmo.applied = mode == LinearGizmoMode3D::Move ? 0 : 1;
          result.began = result.captured = true;
        }
      }
    }
    return result;
  }

  RotationResult3D draw_linear3d(ImDrawList *draw, const Frame &frame, uint32_t object,
                               const sdk::Transform3D &transform, const sdk::Affine3D &parent_world,
                               LinearGizmoMode3D mode, LinearGizmo3D &gizmo) {
    const auto &io = ImGui::GetIO();
    LinearGizmoInput3D input;
    input.mouse = io.MousePos;
    input.down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    input.pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    input.released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    input.shift = io.KeyShift;
    input.cancel = ImGui::IsKeyPressed(ImGuiKey_Escape,false);
    input.focused = !io.AppFocusLost;
    input.enabled = draw != nullptr;
    const ImVec2 bottom{frame.top.x+frame.size.x,frame.top.y+frame.size.y};
    input.hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(frame.top,bottom);
    input.allow_begin = !io.KeyAlt;
    const RotationResult3D result = update_linear3d(frame,object,transform,parent_world,mode,input,gizmo);
    if(!draw) return result;
    draw->PushClipRect(frame.top,bottom,true);
    for(int axis = 0; axis < 3; ++axis) {
      if(!gizmo.visible[axis]) continue;
      const ImVec2 end = gizmo.handles[axis];
      const float x = end.x-gizmo.center.x, y = end.y-gizmo.center.y;
      const float length = std::sqrt(x*x+y*y);
      const ImVec2 direction{x/length,y/length};
      const bool emphasized = gizmo.axis == axis || gizmo.hovered_axis == axis;
      const ImU32 tint = color(axis,emphasized);
      const ImVec2 start{gizmo.center.x+direction.x*12,gizmo.center.y+direction.y*12};
      draw->AddLine(start,end,tint,emphasized ? 2.5f : 1.5f);
      if(mode == LinearGizmoMode3D::Move) {
        const ImVec2 base{end.x-direction.x*8,end.y-direction.y*8};
        draw->AddTriangleFilled(end,{base.x-direction.y*4,base.y+direction.x*4},
                               {base.x+direction.y*4,base.y-direction.x*4},tint);
      } else {
        draw->AddRectFilled({end.x-4,end.y-4},{end.x+4,end.y+4},tint);
      }
      draw->AddText({end.x+6,end.y-6},tint,axis == 0 ? "X" : axis == 1 ? "Y" : "Z");
    }
    if(gizmo.center_visible) {
      const ImU32 tint = color(3,gizmo.axis == 3 || gizmo.hovered_axis == 3);
      draw->AddRectFilled({gizmo.center.x-4,gizmo.center.y-4},{gizmo.center.x+4,gizmo.center.y+4},tint);
    }
    if(gizmo.axis >= 0) {
      char label[80];
      if(mode == LinearGizmoMode3D::Move)
        std::snprintf(label,sizeof(label),"%c  %.3f%s","XYZ"[gizmo.axis],gizmo.applied,input.shift ? "  [0.25 snap]" : "");
      else
        std::snprintf(label,sizeof(label),"%s  x%.2f%s",gizmo.axis == 3 ? "XYZ" : gizmo.axis == 0 ? "X" : gizmo.axis == 1 ? "Y" : "Z",
                      gizmo.applied,input.shift ? "  [0.1 snap]" : "");
      draw->AddText({gizmo.center.x+10,gizmo.center.y+58},color(gizmo.axis,true),label);
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    } else if(gizmo.hovered_axis >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    draw->PopClipRect();
    return result;
  }
}
#endif
