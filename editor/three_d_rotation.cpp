#include "three_d_rotation.hpp"
#ifndef __EMSCRIPTEN__
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace editor {
  namespace {
    using namespace view3d;
    constexpr double pi = 3.14159265358979323846;
    constexpr int segments = 64;
    constexpr float plane_threshold = .08f;
    constexpr Vec local_axes[3]{{1,0,0},{0,1,0},{0,0,1}};

    bool finite(Vec value) noexcept {
      return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
    }

    bool same_transform(const sdk::Transform3D &a, const sdk::Transform3D &b) noexcept {
      return a.x == b.x && a.y == b.y && a.z == b.z &&
        a.rotation_x == b.rotation_x && a.rotation_y == b.rotation_y &&
        a.rotation_z == b.rotation_z && a.rotation_w == b.rotation_w &&
        a.scale_x == b.scale_x && a.scale_y == b.scale_y && a.scale_z == b.scale_z;
    }

    bool normalize(sdk::Transform3D &value) noexcept {
      return sdk::normalize_quaternion3d(value.rotation_x, value.rotation_y,
                                         value.rotation_z, value.rotation_w);
    }

    Vec rotated(const sdk::Transform3D &value, Vec vector) noexcept {
      return rotate(value.rotation_x, value.rotation_y, value.rotation_z, value.rotation_w, vector);
    }

    // Same perspective as view3d::project, with the camera basis/focal length
    // cached once rather than recomputed for every ring segment.
    struct Projection {
      const Frame &frame;
      Vec forward{}, right{}, up{};
      ImVec2 center{};
      float focal = 0, limit_x = 0, limit_y = 0;
      bool valid = false;

      explicit Projection(const Frame &value) : frame(value) {
        const auto &camera = frame.camera;
        if(!std::isfinite(frame.top.x) || !std::isfinite(frame.top.y) ||
           !std::isfinite(frame.size.x) || !std::isfinite(frame.size.y) ||
           frame.size.x < 48 || frame.size.y < 48 ||
           !finite(camera.position) || !finite(camera.target) || !finite(camera.up) ||
           !std::isfinite(camera.fov_degrees) || camera.fov_degrees < 1 || camera.fov_degrees > 179 ||
           !std::isfinite(camera.near_plane) || !std::isfinite(camera.far_plane) ||
           camera.near_plane <= 0 || camera.far_plane <= camera.near_plane) return;
        forward = unit(sub(camera.target, camera.position));
        right = unit(cross(forward, camera.up));
        up = cross(right, forward);
        if(dot(forward, forward) < .5f || dot(right, right) < .5f) return;
        focal = frame.size.y / (2 * std::tan(camera.fov_degrees * float(pi / 360)));
        center = {frame.top.x + frame.size.x * .5f, frame.top.y + frame.size.y * .5f};
        limit_x = std::max(4096.f, frame.size.x) * 4;
        limit_y = std::max(4096.f, frame.size.y) * 4;
        valid = std::isfinite(focal) && focal > 0 &&
                std::isfinite(center.x) && std::isfinite(center.y) &&
                std::isfinite(limit_x) && std::isfinite(limit_y);
      }

      bool project(Vec point, ImVec2 &pixel) const noexcept {
        const Vec relative = sub(point, frame.camera.position);
        const float depth = dot(relative, forward);
        if(!std::isfinite(depth) || depth < frame.camera.near_plane || depth > frame.camera.far_plane) return false;
        const float x = dot(relative, right) * focal / depth;
        const float y = -dot(relative, up) * focal / depth;
        // Near-plane fragments must never submit huge coordinates to ImGui.
        if(!std::isfinite(x) || !std::isfinite(y) || std::fabs(x) > limit_x || std::fabs(y) > limit_y) return false;
        pixel = {center.x + x, center.y + y};
        return std::isfinite(pixel.x) && std::isfinite(pixel.y);
      }

      Vec ray(ImVec2 pixel) const noexcept {
        if(!std::isfinite(pixel.x) || !std::isfinite(pixel.y)) return {};
        return unit(add(forward, add(mul(right, (pixel.x - center.x) / focal),
                                     mul(up, (center.y - pixel.y) / focal))));
      }
    };

    struct Ring {
      ImVec2 points[segments + 1]{};
      bool visible[segments + 1]{};
      Vec normal{}, u{}, v{};
      bool enabled = false;
    };

    void make_ring(const Projection &projection, const sdk::Transform3D &pose,
                   const sdk::Affine3D &parent, Vec pivot, float radius, int axis, Ring &ring) noexcept {
      ring.u = sdk::affine3d_vector(parent, rotated(pose, local_axes[(axis + 1) % 3]));
      ring.v = sdk::affine3d_vector(parent, rotated(pose, local_axes[(axis + 2) % 3]));
      const float length = std::sqrt(std::max(dot(ring.u,ring.u),dot(ring.v,ring.v)));
      if(!finite(ring.u) || !finite(ring.v) || !std::isfinite(length) || length <= 0) return;
      ring.u = mul(ring.u,1 / length);
      ring.v = mul(ring.v,1 / length);
      const Vec area = cross(ring.u,ring.v);
      if(dot(area,area) < 1e-4f) return;
      ring.normal = unit(area);
      const Vec sight = unit(sub(pivot, projection.frame.camera.position));
      if(std::fabs(dot(sight, ring.normal)) < plane_threshold) return;
      ring.enabled = true;
      // A fixed angular step uses a recurrence, not per-vertex trigonometry.
      constexpr double cosine_step = .99518472667219688624;
      constexpr double sine_step = .09801714032956060199;
      double cosine = 1, sine = 0;
      for(int i = 0; i < segments; ++i) {
        const Vec offset = add(mul(ring.u, radius * float(cosine)), mul(ring.v, radius * float(sine)));
        ring.visible[i] = projection.project(add(pivot, offset), ring.points[i]);
        const double next_cosine = cosine * cosine_step - sine * sine_step;
        sine = sine * cosine_step + cosine * sine_step;
        cosine = next_cosine;
      }
      ring.points[segments] = ring.points[0];
      ring.visible[segments] = ring.visible[0];
    }

    float segment_distance_squared(ImVec2 mouse, ImVec2 a, ImVec2 b) noexcept {
      const float x = b.x - a.x, y = b.y - a.y;
      const float squared = x * x + y * y;
      const float along = squared > 0 ? std::clamp(((mouse.x - a.x) * x + (mouse.y - a.y) * y) / squared, 0.f, 1.f) : 0;
      const float dx = mouse.x - a.x - along * x, dy = mouse.y - a.y - along * y;
      return dx * dx + dy * dy;
    }

    bool plane_angle(const Projection &projection, ImVec2 mouse, Vec pivot,
                     Vec normal, Vec u, Vec v, float radius, float &angle) noexcept {
      const Vec direction = projection.ray(mouse);
      const double denominator = double(direction.x) * normal.x + double(direction.y) * normal.y + double(direction.z) * normal.z;
      if(!std::isfinite(denominator) || std::fabs(denominator) < plane_threshold) return false;
      // Intersect in double precision, avoiding a large world-space addition then
      // subtraction when the pivot is far from the world's origin.
      const auto &position = projection.frame.camera.position;
      const double px = double(pivot.x) - position.x;
      const double py = double(pivot.y) - position.y;
      const double pz = double(pivot.z) - position.z;
      const double distance = (px * normal.x + py * normal.y + pz * normal.z) / denominator;
      if(!std::isfinite(distance) || distance <= 0) return false;
      const double depth = distance * dot(direction, projection.forward);
      if(depth < projection.frame.camera.near_plane || depth > projection.frame.camera.far_plane) return false;
      const double x = direction.x * distance - px;
      const double y = direction.y * distance - py;
      const double z = direction.z * distance - pz;
      // The affine parent may shear this plane. Recover coordinates with the
      // dual basis, rather than treating its two axes as orthogonal unit vectors.
      const double uu = dot(u,u), uv = dot(u,v), vv = dot(v,v);
      const double determinant = uu * vv - uv * uv;
      if(!std::isfinite(determinant) || determinant < 1e-4) return false;
      const double along_u = x * u.x + y * u.y + z * u.z;
      const double along_v = x * v.x + y * v.y + z * v.z;
      const double a = (along_u * vv - along_v * uv) / determinant;
      const double b = (along_v * uu - along_u * uv) / determinant;
      if(!std::isfinite(a) || !std::isfinite(b) || std::hypot(a,b) < double(radius) * .02) return false;
      const double measured = std::atan2(b,a);
      if(!std::isfinite(measured)) return false;
      angle = float(measured);
      return true;
    }

    bool compose_rotation(const RotationGizmo3D &gizmo, double angle, sdk::Transform3D &out) noexcept {
      if(!std::isfinite(angle)) return false;
      out = gizmo.start;
      if(angle == 0) return true; // Preserve the exact authored quaternion for a no-op.
      if(!normalize(out)) return false;
      // A local-axis change postmultiplies the start quaternion, never the last
      // preview. Reducing by 4pi keeps trig finite without a 2pi sign discontinuity.
      const double half = std::remainder(angle, 4 * pi) * .5;
      const float sine = float(std::sin(half)), cosine = float(std::cos(half));
      const Vec delta = mul(local_axes[gizmo.axis], sine);
      const float x = out.rotation_x, y = out.rotation_y, z = out.rotation_z, w = out.rotation_w;
      out.rotation_x = w * delta.x + x * cosine + y * delta.z - z * delta.y;
      out.rotation_y = w * delta.y - x * delta.z + y * cosine + z * delta.x;
      out.rotation_z = w * delta.z + x * delta.y - y * delta.x + z * cosine;
      out.rotation_w = w * cosine - x * delta.x - y * delta.y - z * delta.z;
      return normalize(out);
    }

    RotationResult3D cancel(RotationGizmo3D &gizmo, bool mouse_down) noexcept {
      RotationResult3D result;
      result.cancelled = result.captured = true;
      result.transform = gizmo.start;
      gizmo.preview = gizmo.start;
      gizmo.axis = -1;
      gizmo.suppress_until_release = mouse_down;
      return result;
    }

    ImU32 axis_color(int axis, bool emphasized) {
      static const ImVec4 colors[3]{{.95f,.29f,.25f,1},{.30f,.83f,.40f,1},{.29f,.57f,1,1}};
      ImVec4 color = colors[axis];
      if(emphasized) {
        color.x = std::min(1.f, color.x + .18f);
        color.y = std::min(1.f, color.y + .18f);
        color.z = std::min(1.f, color.z + .18f);
      }
      color.w = ImGui::GetStyle().Alpha * (emphasized ? 1.f : .8f);
      return ImGui::ColorConvertFloat4ToU32(color);
    }
  }

  RotationResult3D draw_rotation3d(ImDrawList *draw, const view3d::Frame &frame,
                                 uint32_t object, const sdk::Transform3D &transform,
                                 RotationGizmo3D &gizmo) {
    return draw_rotation3d(draw,frame,object,transform,sdk::Affine3D{},gizmo);
  }

  RotationResult3D draw_rotation3d(ImDrawList *draw, const view3d::Frame &frame,
                                 uint32_t object, const sdk::Transform3D &transform,
                                 const sdk::Affine3D &parent_world, RotationGizmo3D &gizmo) {
    RotationResult3D result;
    result.transform = transform;
    const auto &io = ImGui::GetIO();
    const bool down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const bool dragging = gizmo.axis >= 0 && gizmo.axis < 3;
    const Projection projection(frame);
    if(dragging && (object != gizmo.object || !draw || !projection.valid || io.AppFocusLost ||
                    parent_world.m != gizmo.parent_world.m ||
                    ImGui::IsKeyPressed(ImGuiKey_Escape, false) ||
                    (!same_transform(transform, gizmo.start) && !same_transform(transform, gizmo.preview)))) {
      return cancel(gizmo, down);
    }
    if(gizmo.suppress_until_release) {
      result.captured = true;
      if(!down) gizmo.suppress_until_release = false;
      return result;
    }
    if(!draw || !projection.valid || object == sdk::scene_end) return result;

    if(dragging) {
      result.captured = true;
      float measured = 0;
      const Vec pivot = gizmo.pivot;
      if(plane_angle(projection, io.MousePos, pivot, gizmo.normal, gizmo.ring_u, gizmo.ring_v, gizmo.radius, measured)) {
        const double increment = std::remainder(double(measured) - gizmo.last_angle, 2 * pi);
        const double accumulated = gizmo.angle + increment;
        if(std::isfinite(accumulated)) {
          gizmo.last_angle = measured;
          gizmo.angle = accumulated;
          const double step = pi / 12;
          const double applied = io.KeyShift ? std::round(accumulated / step) * step : accumulated;
          sdk::Transform3D preview;
          if(applied != gizmo.applied_angle && compose_rotation(gizmo, applied, preview)) {
            gizmo.applied_angle = applied;
            if(!same_transform(preview, gizmo.preview)) {
              gizmo.preview = preview;
              result.changed = true;
            }
          }
        }
      }
      result.transform = gizmo.preview;
      if(!down) {
        // A lost button without an actual release (e.g. focus transition) is not
        // an authored edit. The normal release commits exactly once.
        if(!ImGui::IsMouseReleased(ImGuiMouseButton_Left)) return cancel(gizmo, false);
        result.committed = true;
        gizmo.axis = -1;
      }
    }

    sdk::Transform3D pose = dragging ? gizmo.preview : transform;
    if(sdk::validate_transform3d(pose) || !normalize(pose)) {
      return dragging ? cancel(gizmo, down) : result;
    }
    sdk::Affine3D inverse_parent;
    if(!dragging && !sdk::affine3d_inverse(parent_world,inverse_parent)) return result;
    const Vec pivot = sdk::affine3d_point(parent_world,{pose.x,pose.y,pose.z});
    ImVec2 screen;
    if(!projection.project(pivot,screen)) return result;
    const float depth = dot(sub(pivot,frame.camera.position), projection.forward);
    const float pixel_radius = std::min(44.f, std::min(frame.size.x,frame.size.y) * .17f);
    const float label_size = std::min(12.f, ImGui::GetFontSize());
    const float radius = pixel_radius * depth / projection.focal;
    if(!std::isfinite(radius) || radius <= 0) return result;
    Ring rings[3];
    for(int axis = 0; axis < 3; ++axis) make_ring(projection, pose, parent_world, pivot, radius, axis, rings[axis]);

    int hovered = -1;
    float closest = 7.f * 7.f;
    const ImVec2 bottom{frame.top.x + frame.size.x, frame.top.y + frame.size.y};
    const bool canvas_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(frame.top,bottom);
    if(!dragging && !result.captured && canvas_hovered) {
      for(int axis = 0; axis < 3; ++axis) {
        const auto &ring = rings[axis];
        if(!ring.enabled) continue;
        float hit_angle = 0;
        if(!plane_angle(projection,io.MousePos,pivot,ring.normal,ring.u,ring.v,radius,hit_angle)) continue;
        for(int i = 0; i < segments; ++i) {
          if(!ring.visible[i] || !ring.visible[i + 1]) continue;
          const float distance = segment_distance_squared(io.MousePos,ring.points[i],ring.points[i + 1]);
          if(distance < closest) { closest = distance; hovered = axis; }
        }
      }
      if(hovered >= 0 && !io.KeyAlt && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
        const auto &ring = rings[hovered];
        float angle = 0;
        if(plane_angle(projection,io.MousePos,pivot,ring.normal,ring.u,ring.v,radius,angle)) {
          gizmo.axis = hovered;
          gizmo.object = object;
          gizmo.start = gizmo.preview = transform;
          gizmo.parent_world = parent_world;
          gizmo.pivot = pivot;
          gizmo.normal = ring.normal;
          gizmo.ring_u = ring.u;
          gizmo.ring_v = ring.v;
          gizmo.start_angle = gizmo.last_angle = angle;
          gizmo.radius = radius;
          gizmo.angle = gizmo.applied_angle = 0;
          result.began = result.captured = true;
        }
      }
    }

    draw->PushClipRect(frame.top,bottom,true);
    for(int axis = 0; axis < 3; ++axis) {
      const auto &ring = rings[axis];
      if(!ring.enabled) continue;
      const bool active = gizmo.axis == axis;
      const ImU32 color = axis_color(axis, active || hovered == axis);
      const float width = active ? 2.5f : hovered == axis ? 2.f : 1.25f;
      int label = -1;
      for(int i = 0; i < segments; ++i) {
        if(!ring.visible[i] || !ring.visible[i + 1]) continue;
        draw->AddLine(ring.points[i],ring.points[i + 1],color,width);
        const auto &point = ring.points[i];
        if(point.x >= frame.top.x && point.x <= bottom.x && point.y >= frame.top.y && point.y <= bottom.y &&
           (label < 0 || point.y < ring.points[label].y)) label = i;
      }
      if(label >= 0) {
        const char *name = axis == 0 ? "X" : axis == 1 ? "Y" : "Z";
        draw->AddText(ImGui::GetFont(),label_size,{ring.points[label].x + (axis - 1) * 9.f,ring.points[label].y - label_size - 3},color,name);
      }
    }
    if(gizmo.axis >= 0 && gizmo.axis < 3) {
      char label[96];
      std::snprintf(label,sizeof(label),"%c  %.1f deg%s", "XYZ"[gizmo.axis], gizmo.applied_angle * (180 / pi), io.KeyShift ? "  [15 deg snap]" : "");
      draw->AddText(ImGui::GetFont(),label_size,{screen.x + 10,screen.y + pixel_radius + 8},axis_color(gizmo.axis,true),label);
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    } else if(hovered >= 0) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    }
    draw->PopClipRect();
    return result;
  }

  void quaternion_to_xyz_degrees(const sdk::Transform3D &transform, float out[3]) noexcept {
    sdk::Transform3D pose = transform;
    if(!normalize(pose)) { out[0] = out[1] = out[2] = 0; return; }
    const double x = pose.rotation_x, y = pose.rotation_y, z = pose.rotation_z, w = pose.rotation_w;
    // Account for the final float normalization rounding in the matrix entries.
    const double twice = 2 / (x*x + y*y + z*z + w*w);
    const double r00 = 1 - twice * (y*y + z*z);
    const double r10 = twice * (x*y + w*z);
    const double r20 = twice * (x*z - w*y);
    const double cos_y = std::hypot(r00,r10);
    double angle_x = 0, angle_z = 0;
    if(cos_y > 1e-6) {
      angle_x = std::atan2(twice * (y*z + w*x), 1 - twice * (x*x + y*y));
      angle_z = std::atan2(r10,r00);
    } else {
      angle_x = std::atan2(twice * (w*x - y*z), 1 - twice * (x*x + z*z));
    }
    out[0] = float(angle_x * (180 / pi));
    out[1] = float(std::atan2(-r20,cos_y) * (180 / pi));
    out[2] = float(angle_z * (180 / pi));
  }

  void xyz_degrees_to_quaternion(const float degrees[3], sdk::Transform3D &transform) noexcept {
    if(!std::isfinite(degrees[0]) || !std::isfinite(degrees[1]) || !std::isfinite(degrees[2])) return;
    const double x = std::remainder(double(degrees[0]),360) * (pi / 360);
    const double y = std::remainder(double(degrees[1]),360) * (pi / 360);
    const double z = std::remainder(double(degrees[2]),360) * (pi / 360);
    const double sx = std::sin(x), cx = std::cos(x), sy = std::sin(y), cy = std::cos(y), sz = std::sin(z), cz = std::cos(z);
    float qx = float(sx*cy*cz - cx*sy*sz);
    float qy = float(cx*sy*cz + sx*cy*sz);
    float qz = float(cx*cy*sz - sx*sy*cz);
    float qw = float(cx*cy*cz + sx*sy*sz);
    if(!sdk::normalize_quaternion3d(qx,qy,qz,qw)) return;
    transform.rotation_x = qx;
    transform.rotation_y = qy;
    transform.rotation_z = qz;
    transform.rotation_w = qw;
  }
}
#endif
