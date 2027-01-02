#pragma once

#include "ragdoll_inspector.hpp"
#include "three_d_variant.hpp"
#include "three_d_view_math.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

struct ImDrawList;

namespace editor {
  /// @brief Plays the clips of the selected character in a 3D scene view, and shows its skeleton.
  ///
  /// View state only: it poses the renderer's copy of the character through the runtime's own
  /// sdk::SkeletonPlayer3D and never touches the scene document. Each frame, call update() before the view is
  /// drawn, the skeleton functions while it is drawn, and draw_controls() below it.
  class AnimationPreview {
  public:
    /// Game time of one step button press, in seconds.
    static constexpr float frame_seconds = 1.0f / 30;
    /// Longest time one update() plays, so a view that was hidden carries on instead of jumping.
    static constexpr float longest_step_seconds = .1f;

    /// @brief The user's choices. The defaults show the scene as it is saved.
    struct State {
      /// Clip and upper-body clip; empty text is the rest pose or "follow the body". Without a value, the entity's own.
      std::optional<std::string> clip, upper_clip;
      /// Clip to change to, with the entity's fade_seconds; empty text is the rest pose. Without a value, no change.
      std::optional<std::string> blend_to;
      /// Seconds the first clip plays before the change.
      float change_at = .5f;
      /// Seconds into the clip, or from the start of the change. The upper body's clip has its own clock.
      float time = 0, upper_time = 0;
      /// Starts again at the end. Without a value, as the entity's `loop` says.
      std::optional<bool> loop;
      float speed = 1;
      bool playing = false;
    };

    /// @brief Forget the choices at the next update(), and show the saved pose again.
    void reset() noexcept { reset_ = true; }
    /// @brief Pose the selected character. Starts over when anything but `seconds` changes.
    /// @param scene The prepared scene, or null while it cannot be shown.
    /// @param object Selected object, or sdk::scene_end.
    /// @param key The object's stable key.
    /// @param stamp A number that changes when the scene file or its assets are read again.
    /// @param running A game is running.
    /// @param seconds Time since the last call.
    /// @return True when the view must be drawn again.
    bool update(PreviewScene3D *scene, uint32_t object, std::string_view key, uint64_t stamp, bool running, float seconds);
    /// @brief Reports whether the next frame shows another pose.
    bool playing() const noexcept { return rig_.player && state_.playing; }
    /// @brief The current choices.
    const State &state() const noexcept { return state_; }
    /// @brief Length of the slider in seconds, as of the last update(); 0 for a still pose.
    float length() const noexcept { return length_; }
    /// @brief Why there are no controls, or what is wrong with the chosen clip; empty when all is well.
    std::string_view message() const noexcept { return message_; }

    /// @brief Choose the clip and go to its start.
    /// @param name Clip name, empty for the rest pose, or no value for the entity's own.
    void choose_clip(std::optional<std::string> name);
    /// @brief Choose the clip of the upper body.
    /// @param name Clip name, empty to follow the body, or no value for the entity's own.
    void choose_upper_clip(std::optional<std::string> name);
    /// @brief Choose the clip to change to, and go to the start.
    /// @param name Clip name, empty for the rest pose, or no value for no change.
    void blend_to(std::optional<std::string> name);
    /// @brief Play or pause. Playing from the end starts again.
    void play(bool on);
    /// @brief Start again at the end, or stop there.
    void set_loop(bool on) { state_.loop = on; }
    /// @brief Show a moment of the clip or the change. Takes effect at the next update().
    /// @param seconds From 0 to length().
    void seek(float seconds) { seek_ = seconds; }
    /// @brief Pause and move by single frames. Takes effect at the next update().
    /// @param frames Frames of frame_seconds; negative goes back.
    void step(int frames);

    /// @brief Show the skeleton over the character.
    void show_skeleton(bool on) { skeleton_ = on; }
    /// @brief Light up a bone by name at the next update(), also while the skeleton is hidden.
    /// @param object The object whose field names the bone.
    /// @param name Bone name.
    void point_at_bone(uint32_t object, std::string_view name);
    /// @brief Find the bone under the mouse.
    /// @param frame Camera and screen rectangle of the view.
    /// @param mouse Mouse position.
    /// @param over_view The mouse is free and over the view.
    void hover(const view3d::Frame &frame, ImVec2 mouse, bool over_view);
    /// @brief Highlight the bone under the mouse with the bones below it, or none.
    /// @return True when there was a bone, so the click is used up.
    bool click() noexcept;
    /// @brief The bone under the mouse, or -1.
    int hovered_bone() const noexcept { return hovered_; }
    /// @brief The highlighted bones, one bit per bone slot.
    uint32_t highlighted_bones() const noexcept;
    /// @brief The bones of the upper body, one bit per bone slot.
    uint32_t upper_bones() const noexcept;
    /// @brief Where a hit from the view lands: on the highlighted bone, else where the upper body starts, else on the
    /// bone nearest to the middle of the body.
    /// @param scene The prepared scene.
    /// @param object The character.
    /// @param direction World direction of the push.
    /// @return The hit, or nothing for an object without a working Animator3D.
    std::optional<RagdollHit> hit(PreviewScene3D &scene, uint32_t object, view3d::Vec direction) const;
    /// @brief Draw the skeleton over the view, with the name of the bone under the mouse.
    /// @param draw Target.
    /// @param frame Camera and screen rectangle of the view.
    void draw_skeleton(ImDrawList *draw, const view3d::Frame &frame) const;

    /// @brief Height the controls need below the view, including the space above them; 0 without a character.
    float controls_height() const;
    /// @brief Draw the controls at the cursor.
    /// @param scene The scene given to update(); it may have been prepared again since.
    void draw_controls(PreviewScene3D *scene);

  private:
    bool pose(const State &state);
    void advance(float seconds);
    void move_to(float seconds);
    void measure();
    void find_joints(const sdk::Affine3D &root);
    void skeleton_switch();
    template<class Visit> void each_segment(const Visit &visit) const;
    std::string_view clip_name() const noexcept;
    std::string_view upper_clip_name() const noexcept;
    bool loops() const noexcept;

    State state_;
    // Follows the last update() until the scene is prepared again; only valid while the view is drawn.
    sdk::PreviewRig3D rig_;
    uint32_t object_ = sdk::scene_end;
    std::string key_;
    uint64_t stamp_ = 0;
    bool running_ = false, reset_ = false;
    // The character of object_ has been posed and must be put back. changed_: a choice was made since the last update.
    bool posed_ = false, changed_ = false;
    std::optional<float> seek_;
    int steps_ = 0;
    std::string_view message_;
    float length_ = 0;
    // Which clock the slider shows: the upper body's while the body stands still.
    bool upper_leads_ = false;

    bool skeleton_ = false;
    int hovered_ = -1, highlighted_ = -1, pointed_ = -1, upper_bone_ = -1;
    std::string pointed_name_;
    size_t joint_count_ = 0;
    view3d::Vec joints_[sdk::skeleton3d_max_bones], tips_[sdk::skeleton3d_max_bones];
    bool leaf_[sdk::skeleton3d_max_bones] = {};
    float height_ = 0;
  };
}
