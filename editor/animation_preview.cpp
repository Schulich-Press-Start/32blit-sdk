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
  }

  std::string_view AnimationPreview::clip_name() const noexcept { return state_.clip ? std::string_view(*state_.clip) : rig_.animator->clip; }
  std::string_view AnimationPreview::upper_clip_name() const noexcept {
    return rig_.animator->upper_clip;
  }
  bool AnimationPreview::loops() const noexcept { return state_.loop.value_or(rig_.animator->loop); }

  // Puts the player at the chosen moment from scratch, so the pose depends on the choices alone and a scene that was
  // prepared again shows the same one.
  bool AnimationPreview::pose(const State &state) {
    auto &player = *rig_.player;
    const auto &animator = *rig_.animator;
    const auto *body = find(rig_, state.clip ? std::string_view(*state.clip) : animator.clip);
    const auto *upper = upper_bone_ < 0 ? nullptr : find(rig_, animator.upper_clip);
    player.set_upper_body(upper_bone_);
    // A clip that runs for one second at the speed T stands at T.
    if(!player.play(AnimationPart3D::Body, body, {state.time, false}) ||
       !player.play(AnimationPart3D::UpperBody, upper, {state.upper_time, false})) return false;
    player.advance(1);
    return true;
  }

  void AnimationPreview::measure() {
    const auto *body = find(rig_, clip_name()), *upper = upper_bone_ < 0 ? nullptr : find(rig_, upper_clip_name());
    upper_leads_ = false;
    length_ = body ? body->duration : 0;
    if(!(length_ > 0) && upper && upper->duration > 0) {
      upper_leads_ = true;
      length_ = upper->duration;
    }
  }

  // Moves every clock on with the runtime's own player, so clips wrap and stop here as they do in the game.
  void AnimationPreview::advance(float seconds) {
    const bool loop = loops();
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
    auto &leader = upper_leads_ ? state_.upper_time : state_.time;
    // The other clip moves by the same game time.
    advance((seconds - leader) / playable(upper_leads_ ? rig_.animator->upper_speed : rig_.animator->speed));
    leader = std::clamp(seconds, 0.0f, length_);
  }

  bool AnimationPreview::update(PreviewScene3D *scene, uint32_t object, std::string_view key, uint64_t stamp, bool running, float seconds) {
    bool redraw = false;
    rig_ = {};
    message_ = {};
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
      reset_ = posed_ = changed_ = false;
      object_ = object;
      key_ = key;
      stamp_ = stamp;
      running_ = running;
    }
    if(!scene || object == sdk::scene_end || !scene->preview_rig(object, rig_)) { rig_ = {}; return redraw; }
    if(running) {
      message_ = "The game is running. Stop it to play clips here.";
      rig_ = {};
      return redraw;
    }
    if(!rig_.animator->enabled) {
      message_ = "This Animator3D is turned off. Turn on enabled to play its clips here.";
      rig_ = {};
      return redraw;
    }
    // Another animations file may not have the chosen clips.
    if(!known(rig_, state_.clip)) {
      state_ = {};
      changed_ = true;
    }
    upper_bone_ = find_bone(rig_, rig_.animator->upper_bone);
    measure();
    if(!(length_ > 0)) state_.playing = false;
    if(seek_) { move_to(*seek_); seek_.reset(); changed_ = true; }
    if(steps_) { advance(float(std::exchange(steps_, 0)) * frame_seconds); changed_ = true; }
    if(state_.playing) { advance(std::min(seconds, longest_step_seconds) * state_.speed); changed_ = true; }
    redraw |= std::exchange(changed_, false);

    sdk::Affine3D palette[sdk::skeleton3d_max_bones];
    if(!pose(state_) || !rig_.player->palette({}, palette)) {
      // The renderer stops a character for good when it meets such a pose, so it never sees it.
      message_ = "This clip does not fit the skeleton. Choose another one.";
      state_.playing = false;
      pose({});
    }
    posed_ = true;
    return redraw;
  }

  void AnimationPreview::choose_clip(std::optional<std::string> name) {
    state_.clip = std::move(name);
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
    const bool backwards = (upper_leads_ ? rig_.animator->upper_speed : rig_.animator->speed) < 0;
    if(backwards ? now > 0 : now < length_) return;
    state_.time = state_.upper_time = 0;
    if(backwards) (upper_leads_ ? state_.upper_time : state_.time) = length_;
  }

  float AnimationPreview::controls_height() const {
    if(!rig_.player && message_.empty()) return 0;
    return height_ > 0 ? height_ : ImGui::GetFrameHeightWithSpacing() * 2;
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
    constexpr const char *rest = "Rest pose";
    const float wide = font * 9;
    label("Clip", wide, true);
    clip_list("##clip", state_.clip, own_label(animator.clip, rest), rest, animator.clip, [&](auto name) { choose_clip(std::move(name)); });
    item_tooltip("The clip to play here. The scene keeps its own.");

    PreviewTimeline timeline;
    timeline.time = upper_leads_ ? state_.upper_time : state_.time;
    timeline.length = length_;
    timeline.speed = state_.speed;
    timeline.playing = state_.playing;
    timeline.loop = loops();
    const bool looped = timeline.loop;
    const auto result = draw_preview_timeline("timeline", timeline);
    state_.speed = timeline.speed;
    if(timeline.loop != looped) set_loop(timeline.loop);
    if(result.moved) seek(timeline.time);
    if(result.step) step(result.step);
    else if(timeline.playing != state_.playing) play(timeline.playing);

    if(!message_.empty()) wrapped_hint("%.*s", int(message_.size()), message_.data());
    else if(animator.speed == 0) wrapped_hint("speed is 0, so the clip stands still in the game. It plays at normal speed here.");
    ImGui::PopID();
    height_ = ImGui::GetCursorPosY() - top;
  }
}
#endif
