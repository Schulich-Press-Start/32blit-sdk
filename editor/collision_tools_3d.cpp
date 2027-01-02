#include "collision_tools_3d.hpp"

#ifndef __EMSCRIPTEN__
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
}
#endif
