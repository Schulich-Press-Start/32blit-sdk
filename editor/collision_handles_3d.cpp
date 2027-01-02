#include "collision_handles_3d.hpp"

#ifndef __EMSCRIPTEN__
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace editor {
  namespace {
    using namespace view3d;
    using Shape = sdk::PhysicsShape3D;
    // One centimetre: smaller than anything worth colliding with, and far above what the physics refuses.
    constexpr float smallest = .01f, largest = 1000000;
    // The physics refuses a cylinder with a smaller half_height.
    constexpr float lowest_cylinder = .1f;
    // Shift snaps to ten centimetres. Without it, whole millimetres keep the numbers readable.
    constexpr float snap_step = .1f, fine_step = .001f;
    constexpr float pick_pixels = 9, handle_pixels = 4.5f;

    float &axis_of(Vec &v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
    float axis_of(const Vec &v, int axis) { return axis == 0 ? v.x : axis == 1 ? v.y : v.z; }
    Vec unit_axis(int axis, float length = 1) { Vec v{}; axis_of(v, axis) = length; return v; }
    float rounded(float value, float step) { return step > 0 ? std::round(value / step) * step : value; }

    // Full size of a collider along one of its own axes.
    float collider_size(const sdk::Collider3D &c, int axis) {
      switch(c.shape) {
        case Shape::Box: return axis == 0 ? c.size_x : axis == 1 ? c.size_y : c.size_z;
        case Shape::Capsule: return axis == 1 ? 2 * (c.half_height + c.radius) : 2 * c.radius;
        case Shape::Cylinder: return axis == 1 ? 2 * c.half_height : 2 * c.radius;
        default: return 2 * c.radius;
      }
    }
    void set_collider_size(sdk::Collider3D &c, int axis, float size) {
      switch(c.shape) {
        case Shape::Box:
          (axis == 0 ? c.size_x : axis == 1 ? c.size_y : c.size_z) = std::clamp(size, smallest, largest);
          break;
        case Shape::Capsule: {
          // The total height stays while the radius changes, and the radius while the height does.
          const float height = collider_size(c, 1);
          if(axis == 1) c.half_height = std::clamp(size * .5f - c.radius, 0.f, largest);
          else {
            c.radius = std::clamp(size, smallest, std::max(smallest, height)) * .5f;
            c.half_height = std::max(0.f, height * .5f - c.radius);
          }
          break;
        }
        case Shape::Cylinder:
          if(axis == 1) c.half_height = std::clamp(size, lowest_cylinder, largest) * .5f;
          else c.radius = std::clamp(size, smallest, largest) * .5f;
          break;
        default: c.radius = std::clamp(size, smallest, largest) * .5f; break;
      }
    }

    sdk::Collider3D dragged(sdk::Collider3D c, const CollisionDrag3D &drag) {
      float *const offset[3] = {&c.offset_x, &c.offset_y, &c.offset_z};
      if(drag.handle == collision_centre) {
        for(int axis = 0; axis < 3; ++axis) {
          const float moved = axis_of(drag.delta, axis);
          // An axis the pointer hardly follows keeps its exact value.
          if(std::fabs(moved) > drag.step * .5f) *offset[axis] = std::clamp(rounded(*offset[axis] + moved, drag.step), -largest, largest);
        }
        return c;
      }
      const int axis = drag.handle / 2;
      const float side = drag.handle % 2 ? 1.f : -1.f, before = collider_size(c, axis);
      const float wanted = before + side * axis_of(drag.delta, axis) * (drag.both ? 2 : 1);
      set_collider_size(c, axis, rounded(wanted, drag.step));
      if(!drag.both) *offset[axis] = std::clamp(*offset[axis] + side * (collider_size(c, axis) - before) * .5f, -largest, largest);
      return c;
    }
    // A character stands on its entity and has no offset, so its sides move together and its feet stay.
    sdk::CharacterController3D dragged(sdk::CharacterController3D c, const CollisionDrag3D &drag) {
      const int axis = drag.handle / 2;
      const float moved = (drag.handle % 2 ? 1.f : -1.f) * axis_of(drag.delta, axis);
      if(axis == 1) c.height = std::clamp(rounded(c.height + moved, drag.step), std::max(2 * c.radius, c.step_height) + smallest, largest);
      else c.radius = std::clamp(rounded(c.radius + moved, drag.step * .5f), smallest * .5f, std::max(smallest * .5f, c.height * .5f - smallest * .5f));
      return c;
    }
    // A trigger is centred on its entity, so opposite sides move together.
    sdk::TriggerVolume3D dragged(sdk::TriggerVolume3D t, const CollisionDrag3D &drag) {
      const int axis = drag.handle / 2;
      float &half = axis == 0 ? t.half_x : axis == 1 ? t.half_y : t.half_z;
      half = std::clamp(rounded(half + (drag.handle % 2 ? 1.f : -1.f) * axis_of(drag.delta, axis), drag.step * .5f), smallest * .5f, largest);
      return t;
    }
  }

  CollisionHandles3D collision_handles3d(const CollisionValue3D &value, Vec hull_centre) {
    CollisionHandles3D handles;
    const auto put = [&](int id, Vec position) { handles.items[handles.count++] = {id, position}; };
    if(const auto *c = std::get_if<sdk::Collider3D>(&value)) {
      const Vec offset{c->offset_x, c->offset_y, c->offset_z};
      if(c->shape == Shape::Convex) { put(collision_centre, add(offset, hull_centre)); return handles; }
      for(int id = 0; id < 6; ++id) put(id, add(offset, unit_axis(id / 2, (id % 2 ? .5f : -.5f) * collider_size(*c, id / 2))));
      put(collision_centre, offset);
    } else if(const auto *c = std::get_if<sdk::CharacterController3D>(&value)) {
      const Vec waist{0, c->height * .5f, 0};
      for(const int id : {0, 1, 4, 5}) put(id, add(waist, unit_axis(id / 2, id % 2 ? c->radius : -c->radius)));
      put(3, {0, c->height, 0});
    } else if(const auto *t = std::get_if<sdk::TriggerVolume3D>(&value)) {
      const Vec half{t->half_x, t->half_y, t->half_z};
      for(int id = 0; id < 6; ++id) put(id, unit_axis(id / 2, id % 2 ? axis_of(half, id / 2) : -axis_of(half, id / 2)));
    }
    return handles;
  }

  CollisionValue3D drag_collision3d(const CollisionValue3D &start, const CollisionDrag3D &drag) {
    if(!finite(drag.delta)) return start;
    return std::visit([&](const auto &value) -> CollisionValue3D { return dragged(value, drag); }, start);
  }

  // Where the pointer's ray meets the drag plane of the frozen view.
  bool CollisionGizmo3D::measure(ImVec2 mouse, Vec &out) const {
    const Projection projection(frame_);
    if(!projection.valid) return false;
    const Vec ray = projection.ray(mouse);
    const float facing = dot(ray, normal_);
    if(!(std::fabs(facing) > .05f)) return false;
    const float distance = dot(sub(pivot_, projection.position), normal_) / facing;
    if(!(distance > 0) || distance > projection.far_plane) return false;
    out = add(projection.position, mul(ray, distance));
    if(drag_.handle != collision_centre) out = mul(direction_, dot(sub(out, pivot_), direction_));
    return finite(out);
  }

  void CollisionGizmo3D::place(const Projection &projection, Vec hull_centre) {
    spot_count_ = 0;
    const auto handles = collision_handles3d(preview_, hull_centre);
    for(size_t i = 0; i < handles.count; ++i) {
      Spot spot{handles.items[i].id, {}, sdk::affine3d_point(space_, handles.items[i].position), false};
      if(!projection.project(spot.world, spot.at)) continue;
      const Vec direction = unit(sdk::affine3d_vector(space_, unit_axis(spot.id / 2)));
      const Vec sideways = cross(direction, unit(sub(spot.world, projection.position)));
      // A side seen head on cannot be pulled out by a pointer that moves across the screen.
      spot.usable = spot.id == collision_centre || dot(sideways, sideways) > .04f;
      spots_[spot_count_++] = spot;
    }
  }

  CollisionEdit3D CollisionGizmo3D::update(const Frame &frame, uint32_t object, uint64_t revision, const CollisionValue3D &value,
                                           const sdk::Affine3D &space, Vec hull_centre, const CollisionInput3D &input) {
    CollisionEdit3D result;
    hovered_ = -1;
    const Projection projection(frame);
    sdk::Affine3D inverse;
    const bool usable = object != sdk::scene_end && projection.valid && input.focused && sdk::affine3d_inverse(space, inverse);
    if(dragging()) {
      result.captured = true;
      if(!usable || input.cancel || object != object_ || revision != revision_ || space.m != space_.m ||
         value.index() != start_.index() || (!input.down && !input.released)) {
        drag_.handle = -1;
        preview_ = start_;
        wait_for_release_ = input.down;
        result.cancelled = true;
        if(!usable) spot_count_ = 0;
        return result;
      }
      Vec now;
      if(measure(input.mouse, now)) {
        drag_.delta = sdk::affine3d_vector(inverse_, sub(now, grabbed_));
        // A click that does not move changes nothing, also with Shift held.
        drag_.both = input.both;
        drag_.step = input.shift ? snap_step : fine_step;
        preview_ = dot(drag_.delta, drag_.delta) > 0 ? drag_collision3d(start_, drag_) : start_;
      }
      if(!input.down) {
        result.committed = true;
        drag_.handle = -1;
      }
      place(projection, hull_centre);
      return result;
    }
    if(wait_for_release_) {
      result.captured = true;
      wait_for_release_ = input.down;
    }
    if(!usable) { spot_count_ = 0; return result; }
    preview_ = value;
    space_ = space;
    inverse_ = inverse;
    place(projection, hull_centre);
    if(result.captured || !input.hovered) return result;
    float closest = pick_pixels * pick_pixels;
    for(size_t i = 0; i < spot_count_; ++i) {
      const auto &spot = spots_[i];
      if(!spot.usable) continue;
      const float x = input.mouse.x - spot.at.x, y = input.mouse.y - spot.at.y;
      // A side wins over the centre behind it.
      const float distance = x * x + y * y + (spot.id == collision_centre ? .5f : 0);
      if(distance < closest) { closest = distance; hovered_ = spot.id; pivot_ = spot.world; }
    }
    if(hovered_ < 0 || !input.pressed) return result;
    const Vec view = unit(sub(pivot_, projection.position));
    direction_ = hovered_ == collision_centre ? Vec{} : unit(sdk::affine3d_vector(space_, unit_axis(hovered_ / 2)));
    normal_ = hovered_ == collision_centre ? projection.forward : unit(sub(view, mul(direction_, dot(view, direction_))));
    frame_ = frame;
    drag_ = {hovered_, {}, false, 0};
    if(!measure(input.mouse, grabbed_)) { drag_.handle = -1; return result; }
    object_ = object;
    revision_ = revision;
    start_ = value;
    result.captured = true;
    return result;
  }

  void CollisionGizmo3D::draw(ImDrawList *draw, const Frame &frame) const {
    if(!draw || !spot_count_) return;
    const ImVec2 bottom{frame.top.x + frame.size.x, frame.top.y + frame.size.y};
    draw->PushClipRect(frame.top, bottom, true);
    for(size_t i = 0; i < spot_count_; ++i) {
      const auto &spot = spots_[i];
      if(!spot.usable) continue;
      const bool lit = spot.id == drag_.handle || (!dragging() && spot.id == hovered_);
      const float size = lit ? handle_pixels + 1.5f : handle_pixels;
      const ImU32 ink = lit ? IM_COL32(255, 225, 90, 255) : IM_COL32(255, 255, 255, 255);
      if(spot.id == collision_centre) {
        draw->AddCircleFilled(spot.at, size + 1.5f, IM_COL32(20, 20, 20, 255), 16);
        draw->AddCircleFilled(spot.at, size, ink, 16);
      } else {
        draw->AddRectFilled({spot.at.x - size - 1.5f, spot.at.y - size - 1.5f}, {spot.at.x + size + 1.5f, spot.at.y + size + 1.5f}, IM_COL32(20, 20, 20, 255));
        draw->AddRectFilled({spot.at.x - size, spot.at.y - size}, {spot.at.x + size, spot.at.y + size}, ink);
      }
      if(spot.id != drag_.handle) continue;
      char text[96];
      const int axis = spot.id / 2;
      if(const auto *c = std::get_if<sdk::Collider3D>(&preview_)) {
        if(spot.id == collision_centre) std::snprintf(text, sizeof(text), "offset %.3f, %.3f, %.3f", double(c->offset_x), double(c->offset_y), double(c->offset_z));
        else if(c->shape == Shape::Box) std::snprintf(text, sizeof(text), "size_%c %.3f", "xyz"[axis], double(collider_size(*c, axis)));
        else if(axis == 1 && c->shape != Shape::Sphere) std::snprintf(text, sizeof(text), "half_height %.3f", double(c->half_height));
        else std::snprintf(text, sizeof(text), "radius %.3f", double(c->radius));
      } else if(const auto *c = std::get_if<sdk::CharacterController3D>(&preview_)) std::snprintf(text, sizeof(text), axis == 1 ? "height %.3f" : "radius %.3f", double(axis == 1 ? c->height : c->radius));
      else {
        const auto &t = std::get<sdk::TriggerVolume3D>(preview_);
        std::snprintf(text, sizeof(text), "half_%c %.3f", "xyz"[axis], double(axis == 0 ? t.half_x : axis == 1 ? t.half_y : t.half_z));
      }
      const ImVec2 at{spot.at.x + 14, spot.at.y - ImGui::GetFontSize() * .5f}, measured = ImGui::CalcTextSize(text);
      draw->AddRectFilled({at.x - 4, at.y - 2}, {at.x + measured.x + 4, at.y + measured.y + 2}, IM_COL32(20, 20, 20, 220), 3);
      draw->AddText(at, IM_COL32(255, 225, 90, 255), text);
      ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }
    if(!dragging() && hovered_ >= 0) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    draw->PopClipRect();
  }
}
#endif
