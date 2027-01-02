#include "../three_d_transform.hpp"
#include "../three_d_near_plane.hpp"
#include "check.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {
  using namespace editor;
  using namespace editor::view3d;
  constexpr double pi = 3.14159265358979323846;
  bool close(float a, float b, float tolerance = .00002f) { return std::fabs(a-b) <= tolerance; }
  void exact(const sdk::Transform3D &a, const sdk::Transform3D &b) {
    CHECK(a.x == b.x && a.y == b.y && a.z == b.z);
    CHECK(a.rotation_x == b.rotation_x && a.rotation_y == b.rotation_y &&
          a.rotation_z == b.rotation_z && a.rotation_w == b.rotation_w);
    CHECK(a.scale_x == b.scale_x && a.scale_y == b.scale_y && a.scale_z == b.scale_z);
  }
  void unchanged_rotation(const sdk::Transform3D &a, const sdk::Transform3D &b) {
    CHECK(a.rotation_x == b.rotation_x && a.rotation_y == b.rotation_y &&
          a.rotation_z == b.rotation_z && a.rotation_w == b.rotation_w);
  }
  Frame frame(Vec pivot = {}, Vec offset = {0,0,10}) {
    Frame result{};
    result.top = {0,0}; result.size = {640,480};
    result.camera.position = add(pivot,offset); result.camera.target = pivot;
    result.camera.up = {0,1,0}; result.camera.fov_degrees = 60;
    result.camera.near_plane = .1f; result.camera.far_plane = 1000;
    return result;
  }
  ImVec2 pixel(const Frame &view, Vec point) {
    ImVec2 result;
    CHECK(Projection(view).project(point,result));
    return result;
  }
  float radius(const Frame &view, Vec pivot, float pixels = 52) {
    if(view.camera.projection == sdk::Projection3D::Flat) return pixels * view.camera.view_height / view.size.y;
    const float depth = dot(sub(pivot,view.camera.position),unit(sub(view.camera.target,view.camera.position)));
    return pixels * depth * (2*std::tan(view.camera.fov_degrees*float(pi/360))) / view.size.y;
  }
  sdk::Transform3D authored() {
    sdk::Transform3D result;
    result.x = 1; result.y = -2; result.z = .5f;
    // Authored normalization is not an excuse to alter untouched fields.
    result.rotation_w = 2;
    result.scale_x = 2; result.scale_y = 3; result.scale_z = 4;
    return result;
  }
  sdk::Affine3D parent() {
    sdk::Affine3D result;
    // Translated, rotated, nonuniformly scaled parent, with a shear term.
    result.m = {0,-3,.4f,7, 2,.6f,0,-4, 0,0,4,2};
    return result;
  }

  struct Interaction {
    sdk::Transform3D start = authored(), pose = start;
    sdk::Affine3D parent_world{};
    LinearGizmoMode3D mode = LinearGizmoMode3D::Move;
    LinearGizmo3D gizmo;
    LinearGizmoInput3D input;
    Frame view;
    uint32_t object = 77;
    Interaction(sdk::Affine3D parent_value = {}, Vec offset = {0,0,10}) : parent_world(parent_value) {
      view = frame(pivot(),offset);
    }
    Vec pivot() const { return sdk::affine3d_point(parent_world,{start.x,start.y,start.z}); }
    RotationResult3D step() {
      const auto result = update_linear3d(view,object,pose,parent_world,mode,input,gizmo);
      if(result.changed || result.cancelled) pose = result.transform;
      input.pressed = input.released = false;
      return result;
    }
    void begin_axis(int axis) {
      input.mouse = {-100,-100};
      step();
      CHECK(gizmo.visible[axis]);
      input.mouse = gizmo.handles[axis]; input.down = input.pressed = true;
      const auto result = step();
      CHECK(result.began && result.captured && !result.changed);
      CHECK(gizmo.axis == axis && gizmo.object == object);
    }
    void begin_uniform() {
      mode = LinearGizmoMode3D::Scale;
      step();
      CHECK(gizmo.center_visible);
      input.mouse = gizmo.center; input.down = input.pressed = true;
      CHECK(step().began);
      CHECK(gizmo.axis == 3);
    }
    void move_axis(float world_distance) {
      input.mouse = pixel(view,add(pivot(),mul(gizmo.direction,radius(view,pivot())+world_distance)));
    }
    RotationResult3D release() {
      input.down = false; input.released = true;
      return step();
    }
  };

  void move_parent_and_preservation() {
    for(const auto &affine : {sdk::Affine3D{},parent()}) {
      for(int axis = 0; axis < 2; ++axis) {
        Interaction edit(affine);
        edit.begin_axis(axis);
        edit.move_axis(.75f);
        const auto changed = edit.step();
        CHECK(changed.changed && changed.captured && !changed.committed);
        sdk::Affine3D inverse;
        CHECK(sdk::affine3d_inverse(affine,inverse));
        const Vec delta = sdk::affine3d_vector(inverse,axis == 0 ? Vec{.75f,0,0} : Vec{0,.75f,0});
        CHECK(close(edit.pose.x,edit.start.x+delta.x));
        CHECK(close(edit.pose.y,edit.start.y+delta.y));
        CHECK(close(edit.pose.z,edit.start.z+delta.z));
        const Vec before = sdk::affine3d_point(affine,{edit.start.x,edit.start.y,edit.start.z});
        const Vec after = sdk::affine3d_point(affine,{edit.pose.x,edit.pose.y,edit.pose.z});
        CHECK(close(after.x-before.x,axis == 0 ? .75f : 0));
        CHECK(close(after.y-before.y,axis == 1 ? .75f : 0));
        CHECK(close(after.z-before.z,0));
        unchanged_rotation(edit.pose,edit.start);
        CHECK(edit.pose.scale_x == 2 && edit.pose.scale_y == 3 && edit.pose.scale_z == 4);
        const auto release = edit.release();
        CHECK(release.committed && release.captured && !release.cancelled);
        CHECK(!edit.step().committed);
      }
    }
    Interaction z(parent(),{8,6,7});
    z.begin_axis(2); z.move_axis(-.5f); CHECK(z.step().changed);
    CHECK(close(z.pose.z,z.start.z-.125f));
    CHECK(close(z.pose.y,z.start.y-1.f/60));
    CHECK(close(z.pose.x,z.start.x+.005f));
  }

  void scale_axes_and_uniform() {
    for(int axis = 0; axis < 3; ++axis) {
      Interaction edit(parent(),{8,6,7});
      edit.start.rotation_z = edit.start.rotation_w = float(std::sqrt(.5));
      edit.pose = edit.start;
      edit.mode = LinearGizmoMode3D::Scale;
      edit.begin_axis(axis);
      const Vec rotated_axis = axis == 0 ? Vec{0,1,0} : axis == 1 ? Vec{-1,0,0} : Vec{0,0,1};
      const Vec world_axis = unit(sdk::affine3d_vector(edit.parent_world,rotated_axis));
      const ImVec2 expected_handle = pixel(edit.view,add(edit.pivot(),mul(world_axis,radius(edit.view,edit.pivot()))));
      CHECK(close(edit.gizmo.handles[axis].x,expected_handle.x,.0001f));
      CHECK(close(edit.gizmo.handles[axis].y,expected_handle.y,.0001f));
      edit.move_axis(radius(edit.view,edit.pivot())*.5f);
      CHECK(edit.step().changed);
      CHECK(edit.pose.x == edit.start.x && edit.pose.y == edit.start.y && edit.pose.z == edit.start.z);
      unchanged_rotation(edit.pose,edit.start);
      CHECK(close(edit.pose.scale_x,axis == 0 ? 3.f : 2.f));
      CHECK(close(edit.pose.scale_y,axis == 1 ? 4.5f : 3.f));
      CHECK(close(edit.pose.scale_z,axis == 2 ? 6.f : 4.f));
      CHECK(edit.release().committed);
    }
    Interaction uniform(parent());
    uniform.begin_uniform();
    const float delta = 52/std::sqrt(2.f);
    uniform.input.mouse.x += delta; uniform.input.mouse.y -= delta;
    CHECK(uniform.step().changed);
    CHECK(close(uniform.pose.scale_x,4) && close(uniform.pose.scale_y,6) && close(uniform.pose.scale_z,8));
    CHECK(uniform.pose.x == uniform.start.x && uniform.pose.y == uniform.start.y && uniform.pose.z == uniform.start.z);
    unchanged_rotation(uniform.pose,uniform.start);
    CHECK(uniform.release().committed);

    Interaction floor;
    floor.begin_uniform();
    floor.input.mouse.x -= 10000;
    CHECK(floor.step().changed);
    CHECK(floor.pose.scale_x >= .0001f && floor.pose.scale_y >= .0001f && floor.pose.scale_z >= .0001f);
    CHECK(close(floor.pose.scale_x,.0001f,1e-8f));
    CHECK(close(floor.pose.scale_y,.00015f,1e-8f));
    CHECK(close(floor.pose.scale_z,.0002f,1e-8f));
    CHECK(sdk::validate_transform3d(floor.pose) == nullptr);
    floor.input.mouse.x = std::numeric_limits<float>::infinity();
    CHECK(!floor.step().changed);
    CHECK(sdk::validate_transform3d(floor.pose) == nullptr);
  }

  void snapping_and_noop() {
    Interaction move(parent());
    move.begin_axis(0); move.move_axis(.34f); move.input.shift = true;
    CHECK(move.step().changed);
    const Vec before = move.pivot();
    const Vec after = sdk::affine3d_point(move.parent_world,{move.pose.x,move.pose.y,move.pose.z});
    CHECK(close(after.x-before.x,.25f));
    move.input.shift = false;
    CHECK(move.step().changed);
    const Vec unsnapped = sdk::affine3d_point(move.parent_world,{move.pose.x,move.pose.y,move.pose.z});
    CHECK(close(unsnapped.x-before.x,.34f));

    Interaction scale;
    scale.mode = LinearGizmoMode3D::Scale;
    scale.begin_axis(0); scale.move_axis(radius(scale.view,scale.pivot())*.26f);
    scale.input.shift = true;
    CHECK(scale.step().changed);
    CHECK(close(scale.pose.scale_x,2.6f));
    CHECK(scale.pose.scale_y == 3 && scale.pose.scale_z == 4);

    for(const auto mode : {LinearGizmoMode3D::Move,LinearGizmoMode3D::Scale}) {
      Interaction noop(parent()); noop.mode = mode; noop.begin_axis(0);
      CHECK(!noop.step().changed);
      const auto result = noop.release();
      CHECK(result.committed && !result.changed);
      exact(result.transform,noop.start);
      CHECK(!noop.step().committed);
    }
    Interaction back;
    back.begin_axis(0); back.move_axis(.75f); CHECK(back.step().changed);
    back.move_axis(0); CHECK(back.step().changed);
    exact(back.pose,back.start);
    CHECK(back.release().committed);
  }

  void cancellation_and_original_target() {
    for(int reason = 0; reason < 8; ++reason) {
      Interaction edit(parent());
      edit.begin_axis(0); edit.move_axis(.5f); CHECK(edit.step().changed);
      switch(reason) {
        case 0: edit.input.cancel = true; break;
        case 1: edit.input.focused = false; break;
        case 2: edit.input.enabled = false; break;
        case 3: edit.object = 88; break;
        case 4: edit.pose.y += 1; break;
        case 5: edit.mode = LinearGizmoMode3D::Scale; break;
        case 6: edit.parent_world.m[3] += 1; break;
        case 7: edit.view.camera.target = edit.view.camera.position; break;
      }
      const auto result = edit.step();
      CHECK(result.cancelled && result.captured && !result.committed);
      exact(result.transform,edit.start);
      CHECK(edit.gizmo.object == 77 && edit.gizmo.axis == -1);
      CHECK(edit.gizmo.suppress_until_release);
      const auto held = edit.step();
      CHECK(held.captured && !held.cancelled && !held.began && !held.committed);
      edit.input.down = false;
      CHECK(edit.step().captured);
      CHECK(!edit.gizmo.suppress_until_release);
    }
    Interaction lost;
    lost.begin_axis(0); lost.move_axis(.4f); CHECK(lost.step().changed);
    // No authored mouse-release event.
    lost.input.down = false;
    const auto result = lost.step();
    CHECK(result.cancelled && !result.committed);
    exact(result.transform,lost.start);

    Interaction hidden;
    hidden.begin_uniform(); hidden.object = sdk::scene_end;
    CHECK(hidden.step().cancelled && hidden.gizmo.object == 77);
  }

  void degenerate_views_and_capture() {
    Interaction edit;
    edit.step();
    CHECK(edit.gizmo.visible[0] && edit.gizmo.visible[1] && !edit.gizmo.visible[2]);
    edit.input.mouse = edit.gizmo.center; edit.input.down = edit.input.pressed = true;
    // Move's pivot hole remains available to selection.
    CHECK(!edit.step().captured);
    edit.input.mouse = edit.gizmo.handles[0]; edit.input.pressed = true; edit.input.allow_begin = false;
    // Alt navigation is not gizmo capture.
    CHECK(!edit.step().captured);
    edit.input.allow_begin = true; edit.input.pressed = true; edit.input.hovered = false;
    CHECK(!edit.step().captured);
    edit.input.hovered = true; edit.input.pressed = true;
    edit.view.camera.position = add(edit.pivot(),{.01f,0,10});
    edit.step();
    CHECK(!edit.gizmo.visible[2]);

    for(int invalid = 0; invalid < 5; ++invalid) {
      Interaction bad;
      bad.mode = LinearGizmoMode3D::Scale;
      bad.input.down = bad.input.pressed = true;
      bad.input.mouse = pixel(bad.view,bad.pivot());
      switch(invalid) {
        case 0: bad.view.size = {10,10}; break;
        case 1: bad.view.camera.fov_degrees = std::numeric_limits<float>::quiet_NaN(); break;
        case 2: bad.parent_world.m[0] = 0; break;
        case 3: bad.pose.scale_z = 0; break;
        case 4: bad.pose.rotation_w = 0; break;
      }
      const auto result = bad.step();
      CHECK(!result.began && !result.changed && !result.captured);
      CHECK(!bad.gizmo.center_visible);
    }
  }

  // Actual ImGui input frames exercise the drawing entry point, including ring
  // picking and sheared-plane angle recovery; no backend or fake GUI is involved.
  struct RotationUI {
    sdk::Transform3D start = authored(), pose = start;
    sdk::Affine3D parent_world{};
    RotationGizmo3D gizmo;
    Frame view;
    RotationUI(sdk::Affine3D affine = {}, bool flat = false) : parent_world(affine) {
      ImGui::CreateContext();
      auto &io = ImGui::GetIO();
      io.IniFilename = nullptr; io.LogFilename = nullptr;
      io.DisplaySize = {640,480}; io.DeltaTime = 1.f/60;
      io.ConfigInputTrickleEventQueue = false;
      unsigned char *pixels = nullptr; int width = 0, height = 0;
      io.Fonts->GetTexDataAsRGBA32(&pixels,&width,&height);
      view = frame(pivot());
      if(flat) view.camera = flat_view(view.camera,pivot(),5);
    }
    ~RotationUI() { ImGui::DestroyContext(); }
    Vec pivot() const { return sdk::affine3d_point(parent_world,{start.x,start.y,start.z}); }
    RotationResult3D step(ImVec2 mouse, bool down, bool escape = false, bool shift = false, uint32_t object = 77) {
      auto &io = ImGui::GetIO();
      io.AddMousePosEvent(mouse.x,mouse.y);
      io.AddMouseButtonEvent(ImGuiMouseButton_Left,down);
      io.AddKeyEvent(ImGuiKey_Escape,escape);
      io.AddKeyEvent(ImGuiMod_Shift,shift);
      ImGui::NewFrame();
      ImGui::SetNextWindowPos({0,0},ImGuiCond_Always);
      ImGui::SetNextWindowSize({640,480},ImGuiCond_Always);
      ImGui::Begin("Rotation interaction",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|ImGuiWindowFlags_NoSavedSettings);
      const auto result = parent_world.m == sdk::Affine3D{}.m ?
        draw_rotation3d(ImGui::GetWindowDrawList(),view,object,pose,gizmo) :
        draw_rotation3d(ImGui::GetWindowDrawList(),view,object,pose,parent_world,gizmo);
      if(result.changed || result.cancelled) pose = result.transform;
      ImGui::End(); ImGui::Render();
      return result;
    }
    ImVec2 ring(float angle) const {
      // The Z plane maps authored X/Y through the affine parent; use its actual
      // elliptical/sheared geometry, not the implementation's recovered angle.
      const Vec u = sdk::affine3d_vector(parent_world,{1,0,0});
      const Vec v = sdk::affine3d_vector(parent_world,{0,1,0});
      const float maximum = std::sqrt(std::max(dot(u,u),dot(v,v)));
      const float r = radius(view,pivot(),44)/maximum;
      const auto projected=pixel(view,add(pivot(),add(mul(u,r*std::cos(angle)),mul(v,r*std::sin(angle)))));
      return {std::round(projected.x),std::round(projected.y)};
    }
  };

  void rotation_parent_and_root() {
    sdk::Affine3D shear;
    shear.m = {2,1,0,5, 0,1,0,-3, 0,0,3,2};
    for(const bool flat : {false,true}) for(const auto affine : {sdk::Affine3D{},shear}) {
      RotationUI edit(affine,flat);
      const auto start = edit.ring(0);
      edit.step(start,false);
      CHECK(edit.step(start,true).began);
      CHECK(edit.gizmo.axis == 2 && edit.gizmo.object == 77);
      const auto changed = edit.step(edit.ring(float(pi/2)),true);
      CHECK(changed.changed && changed.captured && !changed.committed);
      CHECK(close(edit.pose.rotation_z,float(std::sqrt(.5))));
      CHECK(close(edit.pose.rotation_w,float(std::sqrt(.5))));
      CHECK(edit.pose.rotation_x == 0 && edit.pose.rotation_y == 0);
      CHECK(edit.pose.x == edit.start.x && edit.pose.y == edit.start.y && edit.pose.z == edit.start.z);
      CHECK(edit.pose.scale_x == 2 && edit.pose.scale_y == 3 && edit.pose.scale_z == 4);
      CHECK(edit.step(edit.ring(float(pi/2)),false).committed);
      CHECK(!edit.step(edit.ring(float(pi/2)),false).committed);
    }
    {
      RotationUI edit(shear);
      const auto start = edit.ring(0);
      edit.step(start,false); CHECK(edit.step(start,true).began);
      CHECK(edit.step(edit.ring(float(22*pi/180)),true,false,true).changed);
      CHECK(close(edit.pose.rotation_z,float(std::sin(15*pi/360))));
      CHECK(close(edit.pose.rotation_w,float(std::cos(15*pi/360))));
      const auto cancel = edit.step(edit.ring(float(22*pi/180)),true,true);
      CHECK(cancel.cancelled && cancel.captured);
      exact(cancel.transform,edit.start);
      CHECK(edit.gizmo.object == 77);
      CHECK(edit.step(start,true,false).captured);
      CHECK(edit.step(start,false).captured);
    }
    {
      RotationUI edit(shear);
      const auto start = edit.ring(0);
      edit.step(start,false); CHECK(edit.step(start,true).began);
      CHECK(edit.step(edit.ring(.5f),true).changed);
      const auto cancel = edit.step(edit.ring(.5f),true,false,false,88);
      CHECK(cancel.cancelled && edit.gizmo.object == 77);
      exact(cancel.transform,edit.start);
    }
    {
      sdk::Transform3D pose = authored();
      const float angles[3]{30,-20,40};
      xyz_degrees_to_quaternion(angles,pose);
      float result[3]{}; quaternion_to_xyz_degrees(pose,result);
      CHECK(close(result[0],30,.0001f) && close(result[1],-20,.0001f) && close(result[2],40,.0001f));
      CHECK(pose.x == 1 && pose.y == -2 && pose.z == .5f);
      CHECK(pose.scale_x == 2 && pose.scale_y == 3 && pose.scale_z == 4);
    }
  }
  void keep_world_reparent_transform() {
    sdk::Transform3D child;
    child.x=3;child.y=-2;child.z=5;
    child.rotation_z=float(std::sin(pi/8));child.rotation_w=float(std::cos(pi/8));
    child.scale_x=1.5f;child.scale_y=.75f;child.scale_z=2;
    const auto matrix=[](const sdk::Transform3D &pose) {
      sdk::Transform3DValue value;
      CHECK(sdk::to_transform3d_value(pose,value)==nullptr);
      return sdk::affine3d(value);
    };
    const auto world=matrix(child);
    sdk::Transform3D parent;
    parent.x=-4;parent.y=1;parent.z=2;
    parent.rotation_y=float(std::sin(pi/8));parent.rotation_w=float(std::cos(pi/8));
    parent.scale_x=parent.scale_y=parent.scale_z=2;
    const auto parent_world=matrix(parent);

    sdk::Transform3D local;
    CHECK(local_transform_for_world_pose(world,parent_world,local));
    sdk::Transform3DValue local_value;
    CHECK(sdk::to_transform3d_value(local,local_value)==nullptr);
    const auto reconstructed=sdk::affine3d_multiply(parent_world,sdk::affine3d(local_value));
    for(size_t i=0;i<world.m.size();++i) CHECK(close(world.m[i],reconstructed.m[i],.0001f));

    sdk::Transform3D shear_parent;
    shear_parent.scale_x=2;
    const auto shear_parent_world=matrix(shear_parent);
    sdk::Transform3D rotated_child;
    rotated_child.rotation_z=float(std::sin(pi/8));rotated_child.rotation_w=float(std::cos(pi/8));
    const auto rotated_world=matrix(rotated_child);
    sdk::Transform3D unchanged=authored();const auto before=unchanged;
    CHECK(!local_transform_for_world_pose(rotated_world,shear_parent_world,unchanged));
    exact(unchanged,before);

    sdk::Affine3D singular;
    singular.m[0]=0;
    CHECK(!local_transform_for_world_pose(world,singular,unchanged));
    exact(unchanged,before);
  }

  void flat_view_projects_and_drags() {
    const Vec pivot{3,1,-2};
    const auto lens = frame(pivot,{6,5,7});
    auto view = lens;
    view.camera = flat_view(lens.camera,{20,0,-10},30);
    const Projection seen(view);
    CHECK(seen.valid && seen.flat);
    // What the view looks at keeps its place and size, and depth changes neither.
    const auto center = pixel(view,pivot), beside = pixel(view,add(pivot,seen.right)), behind = pixel(view,add(pivot,add(seen.right,mul(seen.forward,20))));
    CHECK(close(center.x,320,.01f) && close(center.y,240,.01f));
    CHECK(close(beside.x,pixel(lens,add(pivot,seen.right)).x,.01f) && close(beside.x,behind.x,.01f) && close(beside.y,behind.y,.01f));
    // The whole scene is between the clip planes.
    for(const float side : {-30.f,30.f}) {
      const float depth = dot(sub(add(Vec{20,0,-10},mul(seen.forward,side)),seen.position),seen.forward);
      CHECK(depth > view.camera.near_plane && depth < view.camera.far_plane);
    }
    const Vec point{5,3,-1};
    const auto at = pixel(view,point);
    const auto ray = seen.ray(at);
    const auto from = seen.origin(at);
    const auto met = add(from,mul(ray,dot(sub(point,from),ray)));
    CHECK(close(met.x,point.x,.001f) && close(met.y,point.y,.001f) && close(met.z,point.z,.001f));

    for(const auto mode : {LinearGizmoMode3D::Move,LinearGizmoMode3D::Scale}) for(int axis = 0; axis < 3; ++axis) {
      Interaction edit({}, {8,6,7});
      edit.view.camera = flat_view(edit.view.camera,edit.pivot(),12);
      edit.mode = mode;
      edit.begin_axis(axis);
      const float handle = radius(edit.view,edit.pivot());
      edit.move_axis(mode == LinearGizmoMode3D::Move ? .75f : handle);
      CHECK(edit.step().changed);
      const float moved[3]{edit.pose.x-edit.start.x,edit.pose.y-edit.start.y,edit.pose.z-edit.start.z};
      const float scaled[3]{edit.pose.scale_x/edit.start.scale_x,edit.pose.scale_y/edit.start.scale_y,edit.pose.scale_z/edit.start.scale_z};
      for(int i = 0; i < 3; ++i) {
        CHECK(close(moved[i],mode == LinearGizmoMode3D::Move && i == axis ? .75f : 0,.01f));
        CHECK(close(scaled[i],mode == LinearGizmoMode3D::Scale && i == axis ? 2.f : 1.f,.01f));
      }
      CHECK(edit.release().committed);
    }
  }

  // Every overlay shares one unit(): a degenerate vector stays zero instead of inventing a direction.
  void zero_vector_has_no_direction() {
    const Vec zero = unit(Vec{0,0,0});
    CHECK(zero.x == 0 && zero.y == 0 && zero.z == 0);
    Frame degenerate = frame();
    degenerate.camera.target = degenerate.camera.position;
    CHECK(!Projection(degenerate).valid);
  }

  void the_near_plane_stays_in_front_of_what_is_seen() {
    sdk::Camera3DValue camera;
    camera.position = {0, 0, 0};
    camera.target = {0, 0, -10};
    const auto depth = [&](const Vec (&triangle)[3]) {
      NearestSurface surface(camera, 1.5f, .5f);
      surface.include(triangle);
      return surface.depth();
    };
    const auto near_to = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    // A wall right in front, one that passes the eye on its way back, and one that goes through the eye.
    CHECK(near_to(depth({{-5, -5, -.2f}, {5, -5, -.2f}, {0, 5, -.2f}}), .2f));
    CHECK(depth({{-5, -1, 5}, {5, -1, 5}, {0, -1, -50}}) == .5f);
    CHECK(depth({{-5, -.1f, 5}, {5, -.1f, 5}, {0, -.1f, -50}}) < .2f && depth({{-5, -.1f, 5}, {5, -.1f, 5}, {0, -.1f, -50}}) > .1f);
    CHECK(near_to(depth({{-5, 0, 5}, {5, 0, 5}, {0, 0, -50}}), 0));
    // Behind the eye, beside the picture and beyond the limit nothing counts.
    CHECK(depth({{-5, -5, .1f}, {5, -5, .1f}, {0, 5, .1f}}) == .5f);
    CHECK(depth({{3, -1, -.1f}, {5, -1, -.1f}, {4, 1, -.1f}}) == .5f);
    CHECK(depth({{-5, -5, -2}, {5, -5, -2}, {0, 5, -2}}) == .5f);
    NearestSurface surface(camera, 1.5f, .5f);
    CHECK(surface.could_hide({-1, -1, -1}, {1, 1, -.3f}) && !surface.could_hide({-1, -1, -3}, {1, 1, -2}));
    surface.include_box({-1, -1, -1}, {1, 1, -.3f});
    CHECK(surface.depth() > 0 && surface.depth() < .3f);
  }
}

int main() {
  the_near_plane_stays_in_front_of_what_is_seen();
  zero_vector_has_no_direction();
  move_parent_and_preservation();
  scale_axes_and_uniform();
  snapping_and_noop();
  cancellation_and_original_target();
  degenerate_views_and_capture();
  rotation_parent_and_root();
  flat_view_projects_and_drags();
  keep_world_reparent_transform();
  std::puts("3D transform interaction tests passed");
  return EXIT_SUCCESS;
}
