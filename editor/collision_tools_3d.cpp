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

    // Notes under the view's other legends, for the selected object only.
    void legend(ImDrawList *draw, const view3d::Frame &frame, const std::array<std::vector<std::string>, 3> &notes) {
      std::string text;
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
      const bool selected = entry.object == subject.object;
      const auto show = [&](size_t part) {
        ImVec4 color = colors[part];
        color.w = selected ? 1.f : .6f;
        const ImU32 ink = ImGui::GetColorU32(color);
        color.w *= .55f;
        draw_lines3d(draw, frame, outline_.query_lines.data(), outline_.query_lines.size(), ImGui::GetColorU32(color), 1);
        draw_lines3d(draw, frame, outline_.lines.data(), outline_.lines.size(), ink, selected ? 2.f : 1.2f);
        if(selected) notes_[part].assign(outline_.notes.begin(), outline_.notes.begin() + std::ptrdiff_t(outline_.note_count));
      };
      if(entry.collider) { collider_outline3d(*entry.collider, entry.body, entry.hull, world, outline_); show(0); }
      if(entry.character) { character_outline3d(*entry.character, world, parent, outline_); show(1); }
      if(entry.trigger) { trigger_outline3d(*entry.trigger, world, outline_); show(2); }
    }
    legend(draw, frame, notes_);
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
