#include "animation_preview.hpp"
#ifndef __EMSCRIPTEN__
#include "preview_timeline.hpp"
#include "toolbar.hpp"
#include "../libs/game_scene/scene_3d_assets.hpp"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace editor {
  namespace {
    using sdk::AnimationPart3D;
    constexpr float shortest_ending = .5f;

    // A speed of 0 freezes the clip in the game. Played at authored speed here, it can still be judged.
    float playable(float speed) { return speed == 0 ? 1 : speed; }

    const sdk::AnimationClip3D *find(const sdk::PreviewRig3D &rig, std::string_view name) {
      return name.empty() ? nullptr : sdk::find_clip3d(*rig.animations, name);
    }
    bool known(const sdk::PreviewRig3D &rig, const std::optional<std::string> &name) {
      return !name || name->empty() || find(rig, *name);
    }
    int find_bone(const sdk::PreviewRig3D &rig, std::string_view name) {
      if(!name.empty())
        for(size_t i = 0; i < rig.skeleton->bones.size(); ++i) if(rig.skeleton->bones[i].name == name) return int(i);
      return -1;
    }
    float distance_to_segment(ImVec2 p, ImVec2 a, ImVec2 b) {
      const float x = b.x - a.x, y = b.y - a.y, squared = x * x + y * y;
      const float t = squared > 0 ? std::clamp(((p.x - a.x) * x + (p.y - a.y) * y) / squared, 0.0f, 1.0f) : 0;
      return std::hypot(p.x - a.x - t * x, p.y - a.y - t * y);
    }
    float ui_scale() { return ImGui::GetFontSize() / 16; }
  }

  std::string_view AnimationPreview::clip_name() const noexcept { return state_.clip ? std::string_view(*state_.clip) : rig_.animator->clip; }
  std::string_view AnimationPreview::upper_clip_name() const noexcept {
    return state_.upper_clip ? std::string_view(*state_.upper_clip) : rig_.animator->upper_clip;
  }
  bool AnimationPreview::loops() const noexcept { return state_.loop.value_or(rig_.animator->loop); }

  // Puts the player at the chosen moment from scratch, so the pose depends on the choices alone and a scene that was
  // prepared again shows the same one.
  bool AnimationPreview::pose(const State &state) {
    auto &player = *rig_.player;
    const auto &animator = *rig_.animator;
    const auto *body = find(rig_, state.clip ? std::string_view(*state.clip) : animator.clip);
    const auto *upper = upper_bone_ < 0 ? nullptr : find(rig_, state.upper_clip ? std::string_view(*state.upper_clip) : animator.upper_clip);
    player.set_upper_body(upper_bone_);
    if(!state.blend_to) {
      // A clip that runs for one second at the speed T stands at T.
      if(!player.play(AnimationPart3D::Body, body, {state.time, false}) ||
         !player.play(AnimationPart3D::UpperBody, upper, {state.upper_time, false})) return false;
      player.advance(1);
      return true;
    }
    const float speed = playable(animator.speed);
    if(!player.play(AnimationPart3D::Body, body, {speed, animator.loop}) ||
       !player.play(AnimationPart3D::UpperBody, upper, {animator.upper_speed, animator.upper_loop})) return false;
    player.advance(std::min(state.time, state.change_at));
    if(state.time < state.change_at) return true;
    if(!player.play(AnimationPart3D::Body, find(rig_, *state.blend_to), {speed, animator.loop, animator.fade_seconds})) return false;
    player.advance(state.time - state.change_at);
    return true;
  }

  void AnimationPreview::measure() {
    const auto *body = find(rig_, clip_name()), *upper = upper_bone_ < 0 ? nullptr : find(rig_, upper_clip_name());
    upper_leads_ = false;
    if(state_.blend_to) {
      const auto *next = find(rig_, *state_.blend_to);
      const float once = next ? next->duration / std::fabs(playable(rig_.animator->speed)) : 0;
      length_ = state_.change_at + std::max(rig_.animator->fade_seconds + shortest_ending, once);
      return;
    }
    length_ = body ? body->duration : 0;
    if(!(length_ > 0) && upper && upper->duration > 0) {
      upper_leads_ = true;
      length_ = upper->duration;
    }
  }

  // Moves every clock on with the runtime's own player, so clips wrap and stop here as they do in the game.
  void AnimationPreview::advance(float seconds) {
    const bool loop = loops();
    if(state_.blend_to) {
      const float next = state_.time + seconds;
      const bool past = next < 0 || next >= length_;
      if(past && loop) state_.time = next - std::floor(next / length_) * length_;
      else state_.time = std::clamp(next, 0.0f, length_);
      if(past && !loop) state_.playing = false;
      return;
    }
    if(!pose(state_)) { state_.playing = false; return; }
    auto &player = *rig_.player;
    player.set_playback(AnimationPart3D::Body, playable(rig_.animator->speed), loop);
    // Over a moving body, an upper body at speed 0 is a pose that is held on purpose.
    if(upper_leads_) player.set_playback(AnimationPart3D::UpperBody, playable(rig_.animator->upper_speed), loop);
    else player.set_playback(AnimationPart3D::UpperBody, rig_.animator->upper_speed, rig_.animator->upper_loop);
    player.advance(seconds);
    const auto body = player.state(AnimationPart3D::Body), upper = player.state(AnimationPart3D::UpperBody);
    state_.time = body.time;
    state_.upper_time = upper.time;
    if((upper_leads_ ? upper : body).finished) state_.playing = false;
  }

  void AnimationPreview::move_to(float seconds) {
    if(state_.blend_to) { state_.time = std::clamp(seconds, 0.0f, length_); return; }
    auto &leader = upper_leads_ ? state_.upper_time : state_.time;
    // The other clip moves by the same game time.
    advance((seconds - leader) / playable(upper_leads_ ? rig_.animator->upper_speed : rig_.animator->speed));
    leader = std::clamp(seconds, 0.0f, length_);
  }

  bool AnimationPreview::update(PreviewScene3D *scene, uint32_t object, std::string_view key, uint64_t stamp, bool running, float seconds) {
    bool redraw = false;
    rig_ = {};
    message_ = {};
    joint_count_ = 0;
    const auto pointed = std::exchange(pointed_name_, {});
    pointed_ = -1;
    if(reset_ || object != object_ || stamp != stamp_ || running != running_ || key != key_) {
      if(posed_ && scene && scene->preview_rig(object_, rig_)) {
        upper_bone_ = find_bone(rig_, rig_.animator->upper_bone);
        pose({});
        redraw = true;
      }
      rig_ = {};
      state_ = {};
      seek_.reset();
      steps_ = 0;
      hovered_ = highlighted_ = -1;
      reset_ = posed_ = changed_ = false;
      object_ = object;
      key_ = key;
      stamp_ = stamp;
      running_ = running;
    }
    if(!scene || object == sdk::scene_end || !scene->preview_rig(object, rig_)) { rig_ = {}; return redraw; }
    if(!rig_.animator->enabled) {
      message_ = "This Animator3D is turned off. Turn on enabled to play its clips here.";
      rig_ = {};
      return redraw;
    }
    // Another animations file may not have the chosen clips.
    if(!known(rig_, state_.clip) || !known(rig_, state_.upper_clip) || !known(rig_, state_.blend_to)) {
      state_ = {};
      changed_ = true;
    }
    upper_bone_ = find_bone(rig_, rig_.animator->upper_bone);
    measure();
    if(running) {
      // The saved pose stays, so bones can still be looked at and chosen for a hit.
      message_ = "The game is running. Stop it to play clips here. The bones show the saved pose, not the one in the game.";
      state_ = {};
      seek_.reset();
      steps_ = 0;
    }
    if(!(length_ > 0)) state_.playing = false;
    if(seek_) { move_to(*seek_); seek_.reset(); changed_ = true; }
    if(steps_) { advance(float(std::exchange(steps_, 0)) * frame_seconds); changed_ = true; }
    if(state_.playing) { advance(std::min(seconds, longest_step_seconds) * state_.speed); changed_ = true; }
    redraw |= std::exchange(changed_, false);

    sdk::Affine3D root;
    scene->world_transform(object, root);
    sdk::Affine3D palette[sdk::skeleton3d_max_bones];
    if(!pose(state_) || !rig_.player->palette({}, palette)) {
      // The renderer stops a character for good when it meets such a pose, so it never sees it.
      message_ = "This clip does not fit the skeleton. Choose another one.";
      state_.playing = false;
      pose({});
    }
    posed_ = true;
    pointed_ = find_bone(rig_, pointed);
    if(skeleton_ || pointed_ >= 0) find_joints(root);
    return redraw;
  }

  void AnimationPreview::find_joints(const sdk::Affine3D &root) {
    sdk::Affine3D palette[sdk::skeleton3d_max_bones], world[sdk::skeleton3d_max_bones];
    if(!rig_.player->palette(root, palette, world)) return;
    joint_count_ = rig_.bone_count;
    for(size_t i = 0; i < joint_count_; ++i) {
      joints_[i] = {world[i].m[3], world[i].m[7], world[i].m[11]};
      leaf_[i] = true;
      const int parent = rig_.bones[i].parent;
      if(parent < 0) { tips_[i] = joints_[i]; continue; }
      leaf_[size_t(parent)] = false;
      // The file does not say how long the last bone of a limb is: draw half the one before it.
      tips_[i] = view3d::add(joints_[i], view3d::mul(view3d::sub(joints_[i], joints_[size_t(parent)]), .5f));
    }
  }

  // A bone reaches from its own joint to the joints of its children.
  template<class Visit> void AnimationPreview::each_segment(const Visit &visit) const {
    for(size_t i = 0; i < joint_count_; ++i) {
      if(const int parent = rig_.bones[i].parent; parent >= 0) visit(parent, joints_[size_t(parent)], joints_[i]);
      if(leaf_[i]) visit(int(i), joints_[i], tips_[i]);
    }
  }

  void AnimationPreview::choose_clip(std::optional<std::string> name) {
    state_.clip = std::move(name);
    state_.time = state_.upper_time = 0;
    changed_ = true;
  }
  void AnimationPreview::choose_upper_clip(std::optional<std::string> name) {
    state_.upper_clip = std::move(name);
    state_.upper_time = 0;
    changed_ = true;
  }
  void AnimationPreview::blend_to(std::optional<std::string> name) {
    state_.blend_to = std::move(name);
    state_.time = state_.upper_time = 0;
    changed_ = true;
  }
  void AnimationPreview::step(int frames) {
    state_.playing = false;
    steps_ += frames;
  }
  void AnimationPreview::play(bool on) {
    state_.playing = on;
    if(!on || !rig_.player || loops()) return;
    const float now = upper_leads_ ? state_.upper_time : state_.time;
    const bool backwards = !state_.blend_to && (upper_leads_ ? rig_.animator->upper_speed : rig_.animator->speed) < 0;
    if(backwards ? now > 0 : now < length_) return;
    state_.time = state_.upper_time = 0;
    if(backwards) (upper_leads_ ? state_.upper_time : state_.time) = length_;
  }

  void AnimationPreview::point_at_bone(uint32_t object, std::string_view name) {
    if(object == object_) pointed_name_ = name;
  }
  uint32_t AnimationPreview::highlighted_bones() const noexcept {
    return sdk::bone_branch3d(rig_.bones, rig_.bone_count, pointed_ >= 0 ? pointed_ : highlighted_);
  }
  uint32_t AnimationPreview::upper_bones() const noexcept { return sdk::bone_branch3d(rig_.bones, rig_.bone_count, upper_bone_); }

  void AnimationPreview::hover(const view3d::Frame &frame, ImVec2 mouse, bool over_view) {
    hovered_ = -1;
    if(!skeleton_ || !over_view || !joint_count_) return;
    const view3d::Projection projection(frame);
    if(!projection.valid) return;
    // A joint wins from the bones that meet in it.
    float nearest = 7 * ui_scale();
    ImVec2 a, b;
    for(size_t i = 0; i < joint_count_; ++i)
      if(projection.project(joints_[i], a))
        if(const float distance = std::hypot(a.x - mouse.x, a.y - mouse.y); distance < nearest) { nearest = distance; hovered_ = int(i); }
    if(hovered_ >= 0) return;
    each_segment([&](int bone, view3d::Vec from, view3d::Vec to) {
      if(!projection.project(from, a) || !projection.project(to, b)) return;
      if(const float distance = distance_to_segment(mouse, a, b); distance < nearest) { nearest = distance; hovered_ = bone; }
    });
  }
  bool AnimationPreview::click() noexcept {
    highlighted_ = hovered_;
    return hovered_ >= 0;
  }

  std::optional<RagdollHit> AnimationPreview::hit(PreviewScene3D &scene, uint32_t object, view3d::Vec direction) const {
    sdk::PreviewRig3D rig;
    sdk::Affine3D root, inverse, palette[sdk::skeleton3d_max_bones], world[sdk::skeleton3d_max_bones];
    if(!scene.preview_rig(object, rig) || !scene.world_transform(object, root) || !sdk::affine3d_inverse(root, inverse) ||
       !rig.player->palette({}, palette, world)) return {};
    const auto joint = [&](size_t bone) { return view3d::Vec{world[bone].m[3], world[bone].m[7], world[bone].m[11]}; };
    int bone = object == object_ && highlighted_ < int(rig.bone_count) ? highlighted_ : -1;
    if(bone < 0) bone = find_bone(rig, rig.animator->upper_bone);
    if(bone < 0) {
      auto low = joint(0), high = low;
      for(size_t i = 1; i < rig.bone_count; ++i) {
        const auto at = joint(i);
        low = {std::min(low.x, at.x), std::min(low.y, at.y), std::min(low.z, at.z)};
        high = {std::max(high.x, at.x), std::max(high.y, at.y), std::max(high.z, at.z)};
      }
      const auto middle = view3d::mul(view3d::add(low, high), .5f);
      float nearest = INFINITY;
      for(size_t i = 0; i < rig.bone_count; ++i) {
        const auto away = view3d::sub(joint(i), middle);
        if(const float distance = view3d::dot(away, away); distance < nearest) { nearest = distance; bone = int(i); }
      }
    }
    const auto &name = rig.skeleton->bones[size_t(bone)].name;
    return RagdollHit{name.empty() ? "bone " + std::to_string(bone) : name, joint(size_t(bone)),
                      view3d::unit(sdk::affine3d_vector(inverse, direction))};
  }

  void AnimationPreview::draw_skeleton(ImDrawList *draw, const view3d::Frame &frame) const {
    if(!joint_count_) return;
    const view3d::Projection projection(frame);
    if(!projection.valid) return;
    const auto lit = highlighted_bones(), upper = upper_bones();
    const float scale = ui_scale();
    const auto shown = [&](int bone) { return skeleton_ || (lit >> bone & 1u); };
    const auto color = [&](int bone) {
      if(lit >> bone & 1u) return IM_COL32(80, 215, 255, 255);
      return upper >> bone & 1u ? IM_COL32(255, 165, 60, 255) : IM_COL32(225, 232, 245, 255);
    };
    const auto strong = [&](int bone) { return bone == hovered_ || (lit >> bone & 1u); };
    constexpr ImU32 outline = IM_COL32(15, 20, 30, 220);
    draw->PushClipRect(frame.top, {frame.top.x + frame.size.x, frame.top.y + frame.size.y}, true);
    // Every outline first, so none of them cuts through a bone.
    for(const bool edge : {true, false}) {
      each_segment([&](int bone, view3d::Vec from, view3d::Vec to) {
        ImVec2 a, b;
        if(!shown(bone) || !projection.project(from, a) || !projection.project(to, b)) return;
        const float width = (strong(bone) ? 4.0f : 2.2f) * scale;
        draw->AddLine(a, b, edge ? outline : color(bone), edge ? width + 2 * scale : width);
      });
      for(size_t i = 0; i < joint_count_; ++i) {
        ImVec2 at;
        if(!shown(int(i)) || !projection.project(joints_[i], at)) continue;
        const float radius = (strong(int(i)) ? 5.0f : 3.5f) * scale;
        draw->AddCircleFilled(at, edge ? radius + scale : radius, edge ? outline : color(int(i)));
      }
    }
    draw->PopClipRect();
    if(hovered_ < 0) return;
    const auto &name = rig_.skeleton->bones[size_t(hovered_)].name;
    if(name.empty()) ImGui::SetTooltip("Bone %d (no name)", hovered_);
    else ImGui::SetTooltip("%s", name.c_str());
  }

  float AnimationPreview::controls_height() const {
    if(!rig_.player && message_.empty()) return 0;
    return height_ > 0 ? height_ : ImGui::GetFrameHeightWithSpacing() * 2;
  }

  void AnimationPreview::skeleton_switch() {
    ImGui::Checkbox("Skeleton", &skeleton_);
    item_tooltip("Show the bones through the model. Point at a bone for its name, and click it to light it up with the bones below it.");
    if(!skeleton_ || upper_bone_ < 0) return;
    const std::string text = std::string("Orange: upper body, from ") + rig_.animator->upper_bone;
    toolbar_next(text.c_str());
    ImGui::PushStyleColor(ImGuiCol_Text, warning_text_color());
    ImGui::TextUnformatted(text.c_str());
    ImGui::PopStyleColor();
  }

  void AnimationPreview::draw_controls(PreviewScene3D *scene) {
    if(!rig_.player && message_.empty()) { height_ = 0; return; }
    const float top = ImGui::GetCursorPosY();
    if(!rig_.player || !scene || !scene->preview_rig(object_, rig_)) {
      rig_ = {};
      wrapped_hint("%.*s", int(message_.size()), message_.data());
      height_ = ImGui::GetCursorPosY() - top;
      return;
    }
    ImGui::PushID("animation preview");
    if(running_) {
      skeleton_switch();
      wrapped_hint("%.*s", int(message_.size()), message_.data());
      ImGui::PopID();
      height_ = ImGui::GetCursorPosY() - top;
      return;
    }
    const auto &style = ImGui::GetStyle();
    const float font = ImGui::GetFontSize();
    const auto label = [&](const char *text, float width, bool first = false) {
      if(!first) toolbar_next(text, width + style.ItemInnerSpacing.x);
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(text);
      ImGui::SameLine(0, style.ItemInnerSpacing.x);
      ImGui::SetNextItemWidth(width);
    };
    // A list with the choice for no value first, then the one for empty text, then the clips. `own` is listed once.
    const auto clip_list = [&](const char *id, const std::optional<std::string> &value, const std::string &first, const char *empty,
                               std::string_view own, const auto &choose) {
      if(!begin_value_combo(id, !value ? first.c_str() : value->empty() ? empty : value->c_str())) return;
      if(literal_selectable("##first", first.c_str(), !value)) choose(std::nullopt);
      if((!own.empty() || first != empty) && literal_selectable("##empty", empty, value && value->empty())) choose(std::string());
      for(const auto &clip : rig_.animations->clips) {
        if(clip.name == own) continue;
        ImGui::PushID(clip.name.c_str());
        if(literal_selectable("##clip", clip.name.c_str(), value && *value == clip.name)) choose(clip.name);
        ImGui::PopID();
      }
      ImGui::EndCombo();
    };
    const auto own_label = [](std::string_view name, const char *empty) { return name.empty() ? std::string(empty) : std::string(name) + " (saved)"; };
    const auto &animator = *rig_.animator;
    constexpr const char *rest = "Rest pose", *follow = "Follow the body";
    const float wide = font * 9;
    label("Clip", wide, true);
    clip_list("##clip", state_.clip, own_label(animator.clip, rest), rest, animator.clip, [&](auto name) { choose_clip(std::move(name)); });
    item_tooltip("The clip to play here. The scene keeps its own.");
    label("Change to", wide);
    clip_list("##change to", state_.blend_to, "No change", rest, {}, [&](auto name) { blend_to(std::move(name)); });
    item_tooltip("Show how the clip changes into another one, with this entity's fade_seconds.");
    if(state_.blend_to) {
      label("after (s)", font * 3.5f);
      if(numeric_edit<float>("##change at", sdk::FieldType::Float, state_.change_at, state_.change_at, font * 3.5f, .01f, 0, 60)) changed_ = true;
      item_tooltip("How long the first clip plays before the change.");
    }
    if(upper_bone_ >= 0) {
      label("Upper body", wide);
      clip_list("##upper", state_.upper_clip, own_label(animator.upper_clip, follow), follow, animator.upper_clip,
                [&](auto name) { choose_upper_clip(std::move(name)); });
      item_tooltip("The clip for upper_bone and the bones below it, played over the other one.");
    }
    toolbar_next("Skeleton", ImGui::GetFrameHeight());
    skeleton_switch();

    PreviewTimeline timeline;
    timeline.time = upper_leads_ ? state_.upper_time : state_.time;
    timeline.length = length_;
    timeline.speed = state_.speed;
    timeline.playing = state_.playing;
    timeline.loop = loops();
    if(state_.blend_to) {
      timeline.mark_start = state_.change_at;
      timeline.mark_end = state_.change_at + animator.fade_seconds;
    }
    const bool looped = timeline.loop;
    const auto result = draw_preview_timeline("timeline", timeline);
    state_.speed = timeline.speed;
    if(timeline.loop != looped) set_loop(timeline.loop);
    if(result.moved) seek(timeline.time);
    if(result.step) step(result.step);
    else if(timeline.playing != state_.playing) play(timeline.playing);

    if(!message_.empty()) wrapped_hint("%.*s", int(message_.size()), message_.data());
    else if(state_.blend_to && !(animator.fade_seconds > 0)) wrapped_hint("fade_seconds is 0, so the clip changes at once. Try 0.2.");
    else if(animator.speed == 0) wrapped_hint("speed is 0, so the clip stands still in the game. It plays at normal speed here.");
    ImGui::PopID();
    height_ = ImGui::GetCursorPosY() - top;
  }
}
#endif
