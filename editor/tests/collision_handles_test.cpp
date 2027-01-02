// Dragging collision shapes: which values change, where they stop, and how a drag starts, ends and is cancelled.
#include "../collision_box_2d.hpp"
#include "../collision_handles_3d.hpp"
#include "check.hpp"

#include <cmath>
#include <initializer_list>

namespace {
  using namespace editor;
  using view3d::Vec;
  using sdk::Collider3D;
  using sdk::PhysicsShape3D;

  bool near(float a, float b) { return std::fabs(a - b) < .002f; }
  enum Side { left, right, bottom, top, back, front };

  template<class T> T drag(const T &start, int handle, Vec delta, bool both = false, float step = 0) {
    return std::get<T>(drag_collision3d(start, {handle, delta, both, step}));
  }

  void the_opposite_side_of_a_box_stays() {
    Collider3D box;
    box.size_x = 2;
    box.offset_x = 1;
    const auto wider = drag(box, right, {.5f, 9, 9});
    CHECK(near(wider.size_x, 2.5f) && near(wider.offset_x, 1.25f) && wider.size_y == 1 && wider.offset_y == 0);
    const auto narrower = drag(box, left, {.5f, 0, 0});
    CHECK(near(narrower.size_x, 1.5f) && near(narrower.offset_x, 1.25f));
    const auto both = drag(box, right, {.5f, 0, 0}, true);
    CHECK(near(both.size_x, 3) && both.offset_x == 1);
    CHECK(near(drag(box, top, {0, .26f, 0}, false, .1f).size_y, 1.3f));
  }

  void no_drag_makes_a_shape_the_game_refuses() {
    for(const auto shape : {PhysicsShape3D::Box, PhysicsShape3D::Sphere, PhysicsShape3D::Capsule, PhysicsShape3D::Cylinder}) {
      Collider3D collider;
      collider.shape = shape;
      for(int handle = 0; handle <= collision_centre; ++handle) for(const float far : {-50.f, 50.f}) for(const bool both : {false, true})
        for(const float step : {0.f, .1f}) CHECK(!sdk::validate_collider3d(drag(collider, handle, {far, far, far}, both, step)));
    }
    for(const float step : {0.f, .1f}) for(int handle = 0; handle < 6; ++handle) for(const float far : {-50.f, 50.f}) {
      if(handle != bottom) CHECK(!sdk::validate_character_controller3d(drag(sdk::CharacterController3D{}, handle, {far, far, far}, false, step)));
      CHECK(!sdk::validate_trigger_volume3d(drag(sdk::TriggerVolume3D{}, handle, {far, far, far}, false, step)));
    }
    // The side that stays also stays when the other one meets it.
    const auto flat = drag(Collider3D{}, right, {-50, 0, 0});
    CHECK(near(flat.offset_x - flat.size_x * .5f, -.5f));
  }

  void a_capsule_keeps_its_height_or_its_radius() {
    Collider3D capsule;
    capsule.shape = PhysicsShape3D::Capsule;
    capsule.radius = .5f;
    capsule.half_height = 1;
    const auto thin = drag(capsule, right, {-.4f, 0, 0});
    CHECK(near(thin.radius, .3f) && near(thin.half_height, 1.2f) && near(thin.offset_x, -.2f));
    const auto tall = drag(capsule, top, {0, 1, 0});
    CHECK(tall.radius == .5f && near(tall.half_height, 1.5f) && near(tall.offset_y, .5f));
    CHECK(near(drag(capsule, right, {50, 0, 0}).radius, 1.5f));
  }

  void a_character_keeps_its_feet_and_a_trigger_its_centre() {
    sdk::CharacterController3D character;
    CHECK(near(drag(character, top, {0, .4f, 0}).height, 2));
    CHECK(near(drag(character, left, {-.1f, 0, 0}).radius, .45f));
    CHECK(collision_handles3d(character).count == 5);
    CHECK(near(drag(sdk::TriggerVolume3D{}, back, {0, 0, -.5f}).half_z, 1.5f));
  }

  void a_convex_shape_only_moves() {
    Collider3D convex;
    convex.shape = PhysicsShape3D::Convex;
    convex.offset_y = .123f;
    const auto handles = collision_handles3d(convex, {1, 2, 3});
    CHECK(handles.count == 1 && handles.items[0].id == collision_centre && near(handles.items[0].position.y, 2.123f));
    const auto moved = drag(convex, collision_centre, {.52f, .01f, 0}, false, .1f);
    CHECK(near(moved.offset_x, .5f) && moved.offset_y == .123f);
  }

  // A view along -Z from ten metres away. The entity is twice its size and stands half a metre up.
  struct View {
    view3d::Frame frame;
    sdk::Affine3D world;
    CollisionGizmo3D gizmo;
    CollisionValue3D saved = Collider3D{};
    uint64_t revision = 1;
    View() {
      frame.camera.position = {0, 0, 10};
      frame.camera.target = {0, 0, 0};
      frame.top = {0, 0};
      frame.size = {800, 600};
      world.m[0] = world.m[5] = world.m[10] = 2;
      world.m[7] = .5f;
    }
    ImVec2 at(Vec point) const {
      ImVec2 pixel;
      CHECK(view3d::Projection(frame).project(point, pixel));
      return pixel;
    }
    CollisionEdit3D step(ImVec2 mouse, bool down, bool pressed = false, bool cancel = false) {
      CollisionInput3D input;
      input.mouse = mouse;
      input.down = down;
      input.pressed = pressed;
      input.released = !down && gizmo.dragging();
      input.cancel = cancel;
      return gizmo.update(frame, 3, revision, saved, world, {}, input);
    }
    const Collider3D &shown() const { return std::get<Collider3D>(gizmo.value()); }
  };

  void a_drag_follows_the_pointer_and_ends_once(bool flat) {
    View view;
    if(flat) view.frame.camera = view3d::flat_view(view.frame.camera, {}, 3);
    // The right side is one metre from the centre.
    const auto side = view.at({1, .5f, 0});
    CHECK(!view.step({5, 5}, false).captured);
    CHECK(view.step(side, true, true).captured && view.gizmo.dragging());
    const auto held = view.step(view.at({2, .5f, 0}), true);
    CHECK(held.captured && !held.committed);
    // One metre in the world is half a metre of a collider that is drawn twice as large.
    CHECK(near(view.shown().size_x, 1.5f) && near(view.shown().offset_x, .25f) && view.shown().size_y == 1);
    const auto done = view.step(view.at({2, .5f, 0}), false);
    CHECK(done.committed && !view.gizmo.dragging() && std::get<Collider3D>(view.gizmo.start()).size_x == 1);
    CHECK(!view.step(view.at({2, .5f, 0}), false).committed);
    // A click that does not move keeps the exact values.
    view.step(side, true, true);
    CHECK(view.step(side, false).committed && view.shown().size_x == 1 && view.shown().offset_x == 0);
  }

  void escape_and_a_changed_document_cancel() {
    for(const bool edited : {false, true}) {
      View view;
      const auto side = view.at({1, .5f, 0}), away = view.at({3, .5f, 0});
      view.step(side, true, true);
      view.step(away, true);
      CHECK(view.shown().size_x > 1.5f);
      if(edited) ++view.revision;
      const auto result = view.step(away, true, false, !edited);
      CHECK(result.cancelled && result.captured && !result.committed && view.shown().size_x == 1);
      // The button that is still held does nothing more, also not for the selection.
      CHECK(view.step(away, true).captured && !view.gizmo.dragging());
      CHECK(!view.step(away, false).committed);
    }
  }

  void a_2d_box_lands_on_whole_pixels() {
    sdk::BoxCollider2D box;
    box.offset_x = -4;
    box.offset_y = -2;
    const auto right_edge = drag_box(box, {1, 0}, 2.6, 7, false);
    CHECK(right_edge.width == 11 && right_edge.offset_x == -4 && right_edge.height == 8 && right_edge.offset_y == -2);
    const auto corner = drag_box(box, {-1, -1}, 3, -2, false);
    CHECK(corner.offset_x == -1 && corner.width == 5 && corner.offset_y == -4 && corner.height == 10);
    const auto both = drag_box(box, {1, 0}, 2, 0, true);
    CHECK(both.offset_x == -6 && both.width == 12);
    const auto moved = drag_box(box, {0, 0}, 1.4, -1.6, false);
    CHECK(moved.offset_x == -3 && moved.offset_y == -4 && moved.width == 8);
    CHECK(drag_box(box, {1, 0}, -100, 0, false).width == 1 && drag_box(box, {1, 0}, -100, 0, false).offset_x == -4);
    const auto pinched = drag_box(box, {-1, 0}, 100, 0, false);
    CHECK(pinched.width == 1 && pinched.offset_x == 3);
    CHECK(drag_box(box, {1, 0}, -100, 0, true).width == 1);
  }

  void a_2d_drag_starts_on_the_box_and_escape_cancels_it() {
    const CanvasProjection project = [](double x, double y) { return ImVec2(float(x * 10), float(y * 10)); };
    BoxGizmo2D gizmo;
    const std::optional<sdk::BoxCollider2D> box = sdk::BoxCollider2D{};
    const auto step = [&](double x, double y, bool down, bool pressed = false, bool cancel = false) {
      BoxGizmo2D::Input input;
      input.mouse = project(x, y);
      input.x = x;
      input.y = y;
      input.down = down;
      input.pressed = pressed;
      input.released = !down && gizmo.dragging();
      input.cancel = cancel;
      return gizmo.update(1, 1, box, 20, 20, project, input);
    };
    CHECK(!step(15, 15, false).captured);
    CHECK(step(28, 24, true, true).captured && gizmo.handle().x == 1 && gizmo.handle().y == 0);
    step(30, 24, true);
    CHECK(gizmo.preview().width == 10);
    CHECK(step(30, 24, true, false, true).cancelled && !gizmo.dragging());
    step(30, 24, false);
    CHECK(step(24, 24, true, true).captured && gizmo.handle().x == 0 && gizmo.handle().y == 0);
    CHECK(step(26, 23, false).committed && gizmo.preview().offset_x == 2 && gizmo.preview().offset_y == -1);
  }
}

int main() {
  ImGui::CreateContext();
  the_opposite_side_of_a_box_stays();
  no_drag_makes_a_shape_the_game_refuses();
  a_capsule_keeps_its_height_or_its_radius();
  a_character_keeps_its_feet_and_a_trigger_its_centre();
  a_convex_shape_only_moves();
  for(const bool flat : {false, true}) a_drag_follows_the_pointer_and_ends_once(flat);
  escape_and_a_changed_document_cancel();
  a_2d_box_lands_on_whole_pixels();
  a_2d_drag_starts_on_the_box_and_escape_cancels_it();
  ImGui::DestroyContext();
  std::puts("Collision handle tests passed");
  return EXIT_SUCCESS;
}
