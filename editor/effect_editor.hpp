#pragma once

#include "preview_timeline.hpp"
#include "../libs/game_scene/effect_fields.hpp"

#include <functional>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace editor {
  /// @brief Project files and services an effect editor offers.
  struct EffectAssets {
    /// Sprite descriptors without ".sprite.json", and .audio.json files.
    const std::vector<std::string> &sprites, &audio;
    /// Images and meshes, scanned when a list opens.
    std::function<std::vector<std::string>(const char *suffix)> files;
    /// Plays a project-relative WAV; returns an error message or an empty string. Empty where sound is not available.
    std::function<std::string(const std::string &)> play_audio;
    /// Starts creating a new sprite for a layer.
    std::function<void()> new_sprite_layer;
  };

  /// @brief The VFX tab for one effect file: view, settings, layers on a timeline and sounds.
  ///
  /// 2D and 3D effects derive from it, so that both work the same way. The document text owned by the caller's tab is
  /// authoritative: draw() reads it again after source edits and writes each committed visual edit back into it.
  class EffectEditor {
  public:
    virtual ~EffectEditor() = default;

    /// @brief Draws the editor and preview.
    /// @param source Document text; replaced when a visual edit commits.
    /// @param assets What the editor offers.
    /// @return True when `source` changed.
    bool draw(std::string &source, const EffectAssets &assets);
    /// @brief Appends a sprite layer to the document, as one Undo step.
    /// @param source Document text, updated on success.
    /// @param sprite_path Project-relative saved .sprite.json.
    /// @param clip Clip name; empty to show a single cell.
    /// @param cell Atlas cell used when `clip` is empty.
    /// @return An error message, or an empty string on success.
    std::string add_sprite_layer(std::string &source, std::string_view sprite_path, std::string_view clip, unsigned cell);
    /// @brief Reads the source again on the next draw, after it was edited as text; stops playback.
    void invalidate();
    /// @brief Stops playback when the editor was not drawn this frame, so a hidden effect does not play on,
    /// with sound. It carries on when it is shown again. Call once per frame after drawing.
    void finish_frame();
    /// @brief Reports whether the visual editor holds an edit not yet written to the source, or an error.
    /// @return True while saving or Undo would lose or skip that edit.
    bool pending() const;
    /// @brief Reports whether Undo or Redo is possible; never while an edit is pending.
    /// @param redo True to ask about Redo.
    /// @return True when history() would change the source.
    bool can_history(bool redo) const;
    /// @brief Replaces the source with the previous or next committed version.
    /// @param source Document text.
    /// @param redo True for Redo.
    /// @return True when the source changed.
    bool history(std::string &source, bool redo);
    /// @brief The source with the edit that is not written to it yet.
    /// @param note Receives what the effect does not accept; empty when the draft is valid.
    /// @return Document text. An invalid draft is kept as it is, so it can be corrected as text.
    std::string draft(std::string &note) const;
    /// @brief Replaces the source as one Undo step.
    /// @param source Document text.
    /// @param text New text, which need not be a valid effect.
    void replace(std::string &source, std::string text);

  protected:
    /// What both kinds of effect have, as references into the effect being edited.
    struct Common {
      std::string &name;
      unsigned &duration_ms;
      std::string &audio;
      std::vector<sdk::detail::VfxCue> &cues;
    };
    /// A layer's row in the timeline. A `repeat_ms` above 0 draws its bar again that often. `life_ms` is how long
    /// one of its particles can last.
    struct Row {
      std::string name;
      unsigned start_ms = 0, length_ms = 0, repeat_ms = 0, life_ms = 0;
    };

    virtual Common common() noexcept = 0;
    /// The effect being edited as document text.
    virtual std::string write() const = 0;
    /// Reads `text` into the effect being edited. Throws, and then changes nothing.
    virtual void read(const std::string &text) = 0;
    /// Throws when `text` is not a valid effect.
    virtual void check(const std::string &text) const = 0;
    /// The edited effect is valid now: make it the one the view plays. Returns what is missing, such as a file.
    virtual std::string apply() = 0;
    virtual size_t layer_count() const noexcept = 0;
    virtual size_t layer_limit() const noexcept = 0;
    virtual Row row(size_t layer) const = 0;
    virtual unsigned &layer_start(size_t layer) noexcept = 0;
    virtual void copy_layer(size_t layer) = 0;
    virtual void swap_layers(size_t a, size_t b) = 0;
    virtual void erase_layer(size_t layer) = 0;
    /// Why the layers are in this order.
    virtual const char *order_hint() const noexcept = 0;
    /// The items of the "Add layer" popup. Returns true when one was added at the end.
    virtual bool draw_add_layer(const EffectAssets &assets) = 0;
    /// The settings of one layer, and those of the whole effect after its name and duration.
    virtual bool draw_layer(size_t layer, const EffectAssets &assets) = 0;
    virtual bool draw_effect_settings() = 0;
    /// Appends a sprite layer. Throws when the sprite does not fit.
    virtual void append_sprite(std::string stem, std::string_view clip, unsigned cell) = 0;
    /// Draws the effect at `time_ms` in a view of `size`, with its own buttons above it. `restart` forgets what played before.
    virtual void draw_view(float time_ms, bool restart, ImVec2 size) = 0;
    /// Forgets loaded files, so they are read again.
    virtual void reload() = 0;
    /// Keeps values that depend on each other valid after an edit, before the effect is checked.
    virtual void settle() {}
    /// The effect repeats by itself, so its time goes on from round to round.
    virtual bool repeats() const noexcept { return false; }
    /// Nothing more will show; asked from the end of the duration on.
    virtual bool finished() const noexcept { return true; }

    /// The last layer that was chosen; always valid while there are layers.
    size_t selected_layer = 0;

    /// @name Fields with a label above the box
    /// @{
    static bool whole_field(const char *label, unsigned &value, unsigned minimum, unsigned maximum);
    static bool number_field(const char *label, float &value, float speed, double minimum, double maximum);
    static bool range_field(const char *label, blit::ParticleRange &value, float speed, double minimum, double maximum);
    static bool color_field(const char *label, blit::ParticleColor &color);
    /// Colours at birth, in between and at the end.
    static bool color_ramp(blit::ParticleColor &color, blit::ParticleColor &end_color, blit::ParticleColorStop *stops, uint32_t &count, uint32_t limit);
    /// @}

  private:
    friend struct EditorTestAccess;

    void parse(const std::string &source);
    void read_files();
    void play(bool audible);
    void advance(const EffectAssets &assets);
    unsigned timeline_length();
    bool draw_timeline(float height, const EffectAssets &assets);
    bool draw_cue(size_t cue);
    bool draw_settings(const EffectAssets &assets);
    void load_cues();
    std::string file_text(const std::string &path) const { return read_text ? read_text(path) : std::string(); }

    std::vector<std::string> undo_, redo_;
    bool needs_parse_ = true, parsed_once_ = false, visual_pending_ = false, show_sounds_ = false;
    ImGuiID pending_active_ = 0;
    std::string name_input_, parse_error_, authoring_error_, problem_, audio_error_, playback_error_;
    std::string audio_path_;
    std::vector<std::pair<std::string, std::string>> cues_;
    PreviewTimeline timeline_;
    // Moment shown, last moment whose sounds were played, time of the last frame, and where a dragged mark was.
    double time_ms_ = 0, heard_ms_ = -1, clock_ = 0, drag_from_ms_ = 0;
    bool restart_ = true, audible_ = false;
    int draw_frame_ = -1;

  protected:
    /// Reads a project file, or throws. Set by the constructor.
    std::function<std::string(const std::string &)> read_text;
  };
}
