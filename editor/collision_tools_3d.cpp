#include "collision_tools_3d.hpp"
#include "scene_preview.hpp"

#ifndef __EMSCRIPTEN__
#include "collision_fit_3d.hpp"
#include "component_draft.hpp"
#include "component_setup.hpp"
#include "three_d_variant.hpp"
#include "three_d_zone_overlay.hpp"
#include "../libs/game_scene/project_assets.hpp"

#include <imgui.h>

#include <algorithm>
#include <exception>

namespace editor {
  namespace {
    constexpr const char *components[3] = {"Collider3D", "CharacterController3D", "TriggerVolume3D"};
    constexpr ImVec4 colors[3] = {{.96f, .62f, .22f, 1}, {.33f, .80f, .98f, 1}, {.82f, .52f, 1.f, 1}};

    template<class T> std::optional<T> component(const sdk::SceneDocument &document, const sdk::SceneObject &object) {
      T value{};
      bool present = false;
      sdk::SceneError error;
      if(!document.decode(object, value, present, error) || !present) return std::nullopt;
      return value;
    }

    // Help and notes under the view's other legends, for the selected object only.
    void legend(ImDrawList *draw, const view3d::Frame &frame, size_t edited, const std::array<std::vector<std::string>, 3> &notes) {
      std::string text;
      if(edited < notes.size()) text = std::string("Editing ") + components[edited] + ". Shift: steps of 0.1 m." +
                                       (edited == 0 ? " Ctrl: both sides." : "") + " Esc: done.";
      for(size_t part = 0; part < notes.size(); ++part)
        for(const auto &note : notes[part]) text += (text.empty() ? "" : "\n") + std::string(components[part]) + ": " + note;
      if(text.empty()) return;
      const ImVec2 start{frame.top.x + 8.f, frame.top.y + 16.f + 2 * ImGui::GetTextLineHeightWithSpacing()};
      const float wrap = std::min(ImGui::GetFontSize() * 26, frame.size.x * .5f);
      const ImVec2 size = ImGui::CalcTextSize(text.c_str(), nullptr, false, wrap);
      ImVec4 plate = ImGui::GetStyleColorVec4(ImGuiCol_WindowBg);
      plate.w = .85f;
      draw->PushClipRect(frame.top, {frame.top.x + frame.size.x, frame.top.y + frame.size.y}, true);
      draw->AddRectFilled({start.x - 4, start.y - 2}, {start.x + size.x + 4, start.y + size.y + 2}, ImGui::GetColorU32(plate), 3);
      draw->AddText(ImGui::GetFont(), ImGui::GetFontSize(), start, ImGui::GetColorU32(ImGuiCol_Text), text.c_str(), nullptr, wrap);
      draw->PopClipRect();
    }
  }

  void CollisionTools3D::clear_notes() { for(auto &notes : notes_) notes.clear(); }

  const std::vector<std::string> &CollisionTools3D::notes(std::string_view name) const {
    static const std::vector<std::string> none;
    for(size_t part = 0; part < notes_.size(); ++part) if(name == components[part]) return notes_[part];
    return none;
  }

  void CollisionTools3D::read(const CollisionSubject3D &subject, bool all, sdk::ProjectAssets &assets) {
    if(document_ == &subject.document && revision_ == subject.revision && object_ == subject.object && all_ == all) return;
    document_ = &subject.document;
    revision_ = subject.revision;
    object_ = subject.object;
    all_ = all;
    entries_.clear();
    const auto &objects = subject.document.objects();
    const auto read_one = [&](uint32_t index) {
      const auto &object = objects[index];
      Entry entry{index, component<sdk::Collider3D>(subject.document, object),
                  component<sdk::CharacterController3D>(subject.document, object),
                  component<sdk::TriggerVolume3D>(subject.document, object)};
      if(!entry.collider && !entry.character && !entry.trigger) return;
      if(const auto body = component<sdk::RigidBody3D>(subject.document, object))
        entry.body = !body->enabled ? ColliderBody3D::Off : body->mode == sdk::PhysicsMode3D::Static ? ColliderBody3D::Static : ColliderBody3D::Moving;
      if(entry.collider && entry.collider->shape == sdk::PhysicsShape3D::Convex && *entry.collider->convex_mesh) try {
        const auto mesh = assets.mesh3d(entry.collider->convex_mesh);
        std::vector<view3d::Vec> points;
        points.reserve(mesh->vertices.size());
        for(const auto &vertex : mesh->vertices) points.push_back(vertex.position);
        entry.hull = convex_hull3d(std::move(points));
      } catch(const std::exception &) {}  // The view already reports a mesh that cannot be read.
      entries_.push_back(std::move(entry));
    };
    if(all) for(uint32_t i = 0; i < objects.size(); ++i) if(!objects[i].prefab && i != subject.object) read_one(i);
    // Last, so the selected object is drawn over the others.
    if(subject.object < objects.size()) read_one(subject.object);
  }

  void CollisionTools3D::draw(ImDrawList *draw, const view3d::Frame &frame, const CollisionSubject3D &subject, bool all,
                              const PreviewScene3D &scene, sdk::ProjectAssets &assets) {
    clear_notes();
    read(subject, all, assets);
    for(const auto &entry : entries_) {
      sdk::Affine3D world, parent;
      if(!scene.world_transform(entry.object, world) || !scene.parent_transform(entry.object, parent)) continue;
      const bool selected = entry.object == subject.object, dragging = selected && gizmo_.dragging();
      const auto shown = [&](const auto &saved) -> const auto & {
        const auto *preview = dragging ? std::get_if<std::decay_t<decltype(saved)>>(&gizmo_.value()) : nullptr;
        return preview ? *preview : saved;
      };
      const auto show = [&](size_t part) {
        ImVec4 color = colors[part];
        color.w = selected ? 1.f : .6f;
        const ImU32 ink = ImGui::GetColorU32(color);
        color.w *= .55f;
        draw_lines3d(draw, frame, outline_.query_lines.data(), outline_.query_lines.size(), ImGui::GetColorU32(color), 1);
        draw_lines3d(draw, frame, outline_.lines.data(), outline_.lines.size(), ink, selected ? 2.f : 1.2f);
        if(selected && part == edited_)
          draw_lines3d(draw, frame, outline_.guide_lines.data(), outline_.guide_lines.size(), IM_COL32(255, 255, 255, 150), 1);
        if(selected) notes_[part].assign(outline_.notes.begin(), outline_.notes.begin() + std::ptrdiff_t(outline_.note_count));
      };
      if(entry.collider) { collider_outline3d(shown(*entry.collider), entry.body, entry.hull, world, outline_); show(0); }
      if(entry.character) { character_outline3d(shown(*entry.character), world, parent, outline_); show(1); }
      if(entry.trigger) { trigger_outline3d(shown(*entry.trigger), world, outline_); show(2); }
    }
    if(edited_ < notes_.size()) gizmo_.draw(draw, frame);
    legend(draw, frame, edited_, notes_);
  }

  CollisionEdit3D CollisionTools3D::edit(const view3d::Frame &frame, const CollisionSubject3D &subject, std::string_view name,
                                         const PreviewScene3D &scene, sdk::ProjectAssets &assets) {
    edited_ = size_t(std::find(std::begin(components), std::end(components), name) - std::begin(components));
    const Entry *entry = nullptr;
    if(edited_ < notes_.size()) {
      // Keeps what draw() read last when it still holds.
      if(document_ != &subject.document || revision_ != subject.revision || object_ != subject.object) read(subject, all_, assets);
      if(!entries_.empty() && entries_.back().object == subject.object) entry = &entries_.back();
    }
    CollisionValue3D value;
    sdk::Affine3D world, parent;
    bool ready = entry && scene.world_transform(subject.object, world) && scene.parent_transform(subject.object, parent);
    view3d::Vec hull_centre{};
    if(ready && edited_ == 0 && entry->collider) {
      value = *entry->collider;
      if(!entry->hull.points.empty()) {
        view3d::Vec low = entry->hull.points[0], high = low;
        for(const auto &p : entry->hull.points) {
          low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
          high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        hull_centre = view3d::mul(view3d::add(low, high), .5f);
      }
    } else if(ready && edited_ == 1 && entry->character) {
      value = *entry->character;
      const auto feet = character_feet3d(world, parent);
      world = {};
      world.m[3] = feet.x; world.m[7] = feet.y; world.m[11] = feet.z;
    } else if(ready && edited_ == 2 && entry->trigger) value = *entry->trigger;
    else ready = false;
    if(!ready) edited_ = 3;
    const auto &io = ImGui::GetIO();
    CollisionInput3D input;
    input.mouse = io.MousePos;
    input.down = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    input.pressed = ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !io.KeyAlt;
    input.released = ImGui::IsMouseReleased(ImGuiMouseButton_Left);
    input.shift = io.KeyShift;
    input.both = io.KeyCtrl;
    input.cancel = ImGui::IsKeyPressed(ImGuiKey_Escape, false);
    input.focused = !io.AppFocusLost;
    input.hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                    ImGui::IsMouseHoveringRect(frame.top, {frame.top.x + frame.size.x, frame.top.y + frame.size.y});
    return gizmo_.update(frame, ready ? subject.object : sdk::scene_end, subject.revision, value, world, hull_centre, input);
  }

  bool ScenePreview::edit_collision_3d(const view3d::Frame &frame, const CollisionSubject3D &subject, uint32_t target,
                                       const PreviewScene3D &scene, sdk::ProjectAssets &assets) {
    if(!collision_3d_) collision_3d_ = std::make_unique<CollisionTools3D>();
    const auto &io = ImGui::GetIO();
    const bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && !io.WantTextInput;
    // The keys of the transform gizmo go back to it.
    if(over && !collision_3d_->gizmo().dragging() && (ImGui::IsKeyPressed(ImGuiKey_W) || ImGui::IsKeyPressed(ImGuiKey_E) || ImGui::IsKeyPressed(ImGuiKey_R)))
      collision_edit_.clear();
    const auto id = collision_edit_.empty() ? UINT16_MAX : scene_.type_id(collision_edit_);
    if(target >= scene_.objects().size() || !writable_ || scene_.objects()[target].source != 0 || id == UINT16_MAX ||
       !scene_.has_component(scene_.objects()[target], id)) collision_edit_.clear();
    const auto result = collision_3d_->edit(frame, subject, collision_edit_, scene, assets);
    if(result.committed) {
      const auto &gizmo = collision_3d_->gizmo();
      std::visit([&](const auto &before) {
        using T = std::decay_t<decltype(before)>;
        ComponentDraft<T> draft;
        draft.refresh(before);
        draft.value = std::get<T>(gizmo.value());
        if(draft.changed_count()) commit_three_d(target, collision_edit_, draft.changes());
      }, gizmo.start());
    } else if(over && !result.captured && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) collision_edit_.clear();
    return result.captured;
  }

  std::string ScenePreview::fit_collision_3d(const std::filesystem::path &root, uint32_t object, std::string_view name, bool apply) {
    const auto entity = scene_.objects()[object];
    const auto *path = component_value(scene_, entity, "MeshRenderer3D", "mesh");
    if(!path || !*path) return "Add a MeshRenderer3D with a mesh to this entity to fit to it.";
    const std::string mesh_path = path;
    auto collider = component<sdk::Collider3D>(scene_, entity);
    auto character = component<sdk::CharacterController3D>(scene_, entity);
    try {
      const auto assets = assets_3d(root);
      const auto mesh = assets->mesh3d(mesh_path);
      if(!apply) {
        // Only the vertex count can stop a fit before the mesh is measured.
        if(name != "Collider3D" || !collider || collider->shape != sdk::PhysicsShape3D::Convex) return {};
        return fit_collider3d(std::vector<view3d::Vec>(mesh->vertices.size()), mesh_path, *collider);
      }
      const auto *skeleton_path = component_value(scene_, entity, "Animator3D", "skeleton");
      const auto skeleton = skeleton_path && *skeleton_path ? assets->skeleton3d(skeleton_path) : nullptr;
      const auto points = resting_points3d(*mesh, skeleton.get());
      std::string problem;
      const auto commit = [&](const auto &before, const auto &after) {
        ComponentDraft<std::decay_t<decltype(before)>> draft;
        draft.refresh(before);
        draft.value = after;
        if(draft.changed_count() && !commit_three_d(object, name, draft.changes())) problem = notice_;
      };
      if(name == "Collider3D" && collider) {
        const auto before = *collider;
        problem = fit_collider3d(points, mesh_path, *collider);
        if(problem.empty()) commit(before, *collider);
      } else if(name == "CharacterController3D" && character) {
        sdk::Affine3D world;
        // A prefab is not placed, so only its own scale and turn count.
        if(entity.prefab || !prepared_world_transform(object, world)) {
          sdk::Transform3DValue value;
          if(const auto transform = component<sdk::Transform3D>(scene_, entity); transform && !sdk::to_transform3d_value(*transform, value)) world = sdk::affine3d(value);
        }
        const auto before = *character;
        problem = fit_character3d(points, world, *character);
        if(problem.empty()) commit(before, *character);
      }
      if(!problem.empty()) notice_ = problem;
      return problem;
    } catch(const std::exception &error) { return std::string("The mesh cannot be measured: ") + error.what(); }
  }
}
#endif
