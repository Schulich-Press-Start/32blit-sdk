#include "effect_editor.hpp"
#include "edit_history.hpp"
#include "frame_pacing.hpp"
#include "../libs/world/audio_descriptor.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace editor {
  using namespace sdk::detail;

  bool EffectEditor::whole_field(const char *label, unsigned &value, unsigned minimum, unsigned maximum) {
    ImGui::TextUnformatted(label);
    unsigned next = value;
    ImGui::PushID(label);
    const bool committed = numeric_edit<unsigned>("##value", sdk::FieldType::UInt32, value, next, -1.0f, 1.0f, minimum, maximum);
    ImGui::PopID();
    return committed && std::exchange(value, next) != next;
  }
  bool EffectEditor::number_field(const char *label, float &value, float speed, double minimum, double maximum) {
    ImGui::TextUnformatted(label);
    float next = value;
    ImGui::PushID(label);
    const bool committed = numeric_edit<float>("##value", sdk::FieldType::Float, value, next, -1.0f, speed, minimum, maximum);
    ImGui::PopID();
    return committed && std::exchange(value, next) != next;
  }
  bool EffectEditor::range_field(const char *label, blit::ParticleRange &value, float speed, double minimum, double maximum) {
    ImGui::TextUnformatted(label);
    float pair[]{value.min, value.max};
    ImGui::PushID(label);
    const bool committed = numeric_pair<float>("##min", "##max", sdk::FieldType::Float, pair, speed, minimum, maximum);
    ImGui::PopID();
    if(!committed) return false;
    // The box that was edited wins over the other one.
    if(pair[0] > pair[1]) (pair[0] != value.min ? pair[1] : pair[0]) = pair[0] != value.min ? pair[0] : pair[1];
    value = {pair[0], pair[1]};
    return true;
  }
  bool EffectEditor::color_field(const char *label, blit::ParticleColor &color) {
    float rgba[]{color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f};
    ImGui::AlignTextToFramePadding();
    ImGui::PushID(label);
    const bool changed = color_edit_button("##color", rgba, label);
    ImGui::PopID();
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
    if(!changed) return false;
    const auto byte = [](float value) { return uint8_t(std::lround(value * 255)); };
    color = {byte(rgba[0]), byte(rgba[1]), byte(rgba[2]), byte(rgba[3])};
    return true;
  }
  bool EffectEditor::color_ramp(blit::ParticleColor &color, blit::ParticleColor &end_color, blit::ParticleColorStop *stops, uint32_t &count, uint32_t limit) {
    bool changed = color_field("Start colour and opacity", color);
    for(uint32_t i = 0; i < count; ++i) {
      ImGui::PushID(int(i));
      changed |= color_field("Colour in between", stops[i].color);
      const double before = i ? double(stops[i - 1].at) + .001 : .001, after = i + 1 < count ? double(stops[i + 1].at) - .001 : .999;
      changed |= number_field("At (part of its life)", stops[i].at, .01f, before, after);
      if(compact_button("Remove colour")) {
        std::copy(stops + i + 1, stops + count, stops + i);
        --count;
        ImGui::PopID();
        return true;
      }
      ImGui::PopID();
    }
    ImGui::BeginDisabled(count == limit);
    if(compact_button("Add colour in between")) {
      const float previous = count ? stops[count - 1].at : 0;
      stops[count] = {(previous + 1) / 2, count ? stops[count - 1].color : color};
      ++count;
      changed = true;
    }
    ImGui::EndDisabled();
    changed |= color_field("End colour and opacity", end_color);
    return changed;
  }

  void EffectEditor::load_cues() {
    const auto &path = common().audio;
    if(path == audio_path_) return;
    audio_path_ = path;
    audio_error_.clear();
    cues_.clear();
    if(path.empty()) return;
    try {
      const auto text = file_text(path);
      const auto json = sdk::parse_audio_descriptor(text);
      for(auto it = json.begin(); it != json.end(); ++it) cues_.emplace_back(it.key(), sdk::audio_cue_path(it.key(), *it));
    } catch(const std::exception &error) { audio_error_ = path + ": " + error.what(); }
  }

  void EffectEditor::parse(const std::string &source) {
    needs_parse_ = false;
    parse_error_.clear();
    authoring_error_.clear();
    visual_pending_ = false;
    pending_active_ = 0;
    try {
      read(source);
      name_input_ = common().name;
      selected_layer = layer_count() ? std::min(selected_layer, layer_count() - 1) : 0;
      audio_path_.clear();
      load_cues();
      problem_ = apply();
      restart_ = true;
      // An opened effect plays straight away, without sound; Undo keeps the moment that is shown.
      if(!std::exchange(parsed_once_, true)) play(false);
    } catch(const std::exception &error) { parse_error_ = error.what(); }
  }

  void EffectEditor::read_files() {
    reload();
    audio_path_.clear();
    load_cues();
    problem_ = apply();
    restart_ = true;
  }

  void EffectEditor::play(bool audible) {
    audible_ = audible;
    playback_error_.clear();
    timeline_.playing = true;
    if((!repeats() || !timeline_.loop) && time_ms_ >= common().duration_ms) {
      time_ms_ = 0;
      restart_ = true;
    }
    heard_ms_ = time_ms_ > 0 ? time_ms_ : -1;
  }

  void EffectEditor::invalidate() { needs_parse_ = true; }
  void EffectEditor::finish_frame() {
    if(draw_frame_ != ImGui::GetFrameCount()) clock_ = 0;
  }
  bool EffectEditor::pending() const {
    return !needs_parse_ && parse_error_.empty() && (visual_pending_ || !authoring_error_.empty() || name_input_ != const_cast<EffectEditor *>(this)->common().name);
  }
  bool EffectEditor::can_history(bool redo) const { return !pending() && !(redo ? redo_ : undo_).empty(); }
  bool EffectEditor::history(std::string &source, bool redo) {
    if(!can_history(redo)) return false;
    auto &from = redo ? redo_ : undo_, &to = redo ? undo_ : redo_;
    to.push_back(source);
    source = std::move(from.back());
    from.pop_back();
    parse(source);
    return true;
  }
  std::string EffectEditor::draft(std::string &note) const {
    auto &name = const_cast<EffectEditor *>(this)->common().name;
    const auto kept = name;
    if(vfx_label(name_input_)) name = name_input_;
    else note = "Effect name: " + name_input_;
    auto text = write();
    name = kept;
    try { check(text); }
    catch(const std::exception &error) { note = std::string(error.what()) + " Correct it with Show Text."; }
    return text;
  }
  void EffectEditor::replace(std::string &source, std::string text) {
    push_history(undo_, std::exchange(source, std::move(text)));
    redo_.clear();
    invalidate();
  }

  std::string EffectEditor::add_sprite_layer(std::string &source, std::string_view sprite_path, std::string_view clip, unsigned cell) {
    constexpr std::string_view suffix = ".sprite.json";
    if(!vfx_has_suffix(sprite_path, suffix)) return "Choose a saved sprite descriptor.";
    std::string stem(sprite_path.substr(0, sprite_path.size() - suffix.size()));
    if(!vfx_relative_path(stem) || vfx_has_suffix(stem, suffix)) return "The saved sprite path is not a valid VFX sprite stem.";
    if(needs_parse_) parse(source);
    if(pending()) return "Apply or discard the effect's visual edits before adding a layer.";
    if(!parse_error_.empty()) return "Repair the effect descriptor before adding a sprite layer.";
    if(layer_count() >= layer_limit()) return "The effect already has " + std::to_string(layer_limit()) + " layers.";
    try {
      append_sprite(std::move(stem), clip, cell);
      selected_layer = layer_count() - 1;
      auto text = write();
      check(text);
      push_history(undo_, std::exchange(source, std::move(text)));
      redo_.clear();
      problem_ = apply();
      restart_ = true;
      return {};
    } catch(const std::exception &error) {
      parse(source);
      return error.what();
    }
  }

  // Moves the time on and plays the sounds on the way.
  void EffectEditor::advance(const EffectAssets &assets) {
    const double now = ImGui::GetTime() * 1000, passed = clock_ > 0 ? std::min(now - clock_, 100.0) : 0;
    clock_ = now;
    if(!timeline_.playing || !problem_.empty() || !authoring_error_.empty()) return;
    request_frame();
    const auto effect = common();
    const double length = effect.duration_ms;
    time_ms_ += passed * double(timeline_.speed);
    const double before = std::exchange(heard_ms_, time_ms_);
    if(audible_ && assets.play_audio) for(const auto &cue : effect.cues) {
      const double round = repeats() ? std::floor(time_ms_ / length) * length : 0;
      const auto reached = [&](double at) { return at > before && at <= time_ms_; };
      if(!reached(round + cue.at_ms) && !(round > 0 && reached(round - length + cue.at_ms))) continue;
      const auto sound = std::find_if(cues_.begin(), cues_.end(), [&](const auto &entry) { return entry.first == cue.cue; });
      const auto error = sound == cues_.end() ? "There is no sound with this ID." : assets.play_audio(sound->second);
      if(!error.empty()) playback_error_ = "Cue '" + cue.cue + "': " + error;
    }
    if(repeats()) {
      if(timeline_.loop || time_ms_ < length) return;
      time_ms_ = length;
      timeline_.playing = false;
      return;
    }
    if(time_ms_ < length || !finished()) return;
    // A short pause makes one play tell apart from the next.
    if(time_ms_ < length + 300 && timeline_.loop) return;
    time_ms_ = timeline_.loop ? 0 : length;
    heard_ms_ = timeline_.loop ? -1 : length;
    restart_ = timeline_.loop;
    timeline_.playing = timeline_.loop;
  }

  // One cue's row in the settings. Returns true when it changed.
  bool EffectEditor::draw_cue(size_t index) {
    auto effect = common();
    auto &cue = effect.cues[index];
    bool changed = false;
    ImGui::PushID(int(index));
    ImGui::SetNextItemWidth(labelled_item_width("Sound", compact_square_size() + ImGui::GetStyle().ItemSpacing.x));
    if(begin_value_combo("Sound", cue.cue.c_str())) {
      for(const auto &[id, wav] : cues_) {
        if(ImGui::Selectable(id.c_str(), id == cue.cue) && id != cue.cue) {
          cue.cue = id;
          changed = true;
        }
        item_tooltip("%s", wav.c_str());
      }
      ImGui::EndCombo();
    }
    ImGui::SameLine();
    const bool remove = remove_button("##remove cue");
    item_tooltip("Remove this sound");
    changed |= whole_field("At (ms)", cue.at_ms, 0, effect.duration_ms);
    if(remove) {
      effect.cues.erase(effect.cues.begin() + std::ptrdiff_t(index));
      changed = true;
    }
    ImGui::PopID();
    return changed;
  }

  bool EffectEditor::draw_settings(const EffectAssets &assets) {
    auto effect = common();
    bool changed = false;
    constexpr auto open = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if(layer_count()) {
      const auto title = "Layer: " + row(selected_layer).name;
      std::string buffer;
      const char *shown = fit_text(title.c_str(), ImGui::GetContentRegionAvail().x - ImGui::GetFontSize() * 3, buffer);
      if(disclosure_separator_row("##layer settings", shown, open)) {
        ImGui::PushID("layer");
        changed |= draw_layer(selected_layer, assets);
        ImGui::PopID();
      }
    }
    if(disclosure_separator_row("##effect settings", "Effect", open)) {
      ImGui::SetNextItemWidth(labelled_item_width("Name"));
      // A name is one edit: it applies when typing ends.
      ImGui::InputText("Name", &name_input_);
      if(ImGui::IsItemDeactivated() && name_input_ != effect.name) {
        if(vfx_label(name_input_)) {
          effect.name = name_input_;
          changed = true;
        }
      }
      if(!vfx_label(name_input_)) ImGui::TextWrapped("An effect needs a name. Save and Undo wait for it.");
      unsigned shortest = 1;
      for(size_t i = 0; i < layer_count(); ++i) shortest = std::max(shortest, layer_start(i) + 1);
      for(const auto &cue : effect.cues) shortest = std::max(shortest, cue.at_ms);
      changed |= whole_field("Duration (ms)", effect.duration_ms, shortest, vfx_duration_limit);
      item_tooltip("It must contain every layer start and sound, so at least %u ms.", shortest);
      changed |= draw_effect_settings();
      if(problem_.empty() && !visual_pending_ && compact_button("Read the files again")) read_files();
      item_tooltip("Use this after you changed a picture, mesh or sound in another program.");
    }
    if(std::exchange(show_sounds_, false)) ImGui::SetNextItemOpen(true);
    if(disclosure_separator_row("##sounds", "Sounds", effect.audio.empty() ? open & ~ImGuiTreeNodeFlags_DefaultOpen : open)) {
      ImGui::SetNextItemWidth(labelled_item_width("Sound list"));
      if(begin_value_combo("Sound list", effect.audio.empty() ? "None" : effect.audio.c_str())) {
        if(ImGui::Selectable("None", effect.audio.empty()) && !effect.audio.empty()) {
          effect.audio.clear();
          effect.cues.clear();
          changed = true;
        }
        for(const auto &path : assets.audio) {
          if(!vfx_relative_path(path) || !ImGui::Selectable(path.c_str(), path == effect.audio) || path == effect.audio) continue;
          effect.audio = path;
          changed = true;
        }
        if(assets.audio.empty()) ImGui::TextDisabled("Make one with File > New > Audio cues.");
        ImGui::EndCombo();
      }
      item_tooltip("The .audio.json file that names this effect's sounds.");
      load_cues();
      if(!audio_error_.empty()) ImGui::TextWrapped("%s", audio_error_.c_str());
      for(size_t i = 0; i < effect.cues.size(); ++i) {
        const size_t before = effect.cues.size();
        changed |= draw_cue(i);
        if(effect.cues.size() != before) break;
      }
      ImGui::BeginDisabled(cues_.empty() || effect.cues.size() >= vfx_cue_limit);
      if(compact_button("Add sound")) {
        effect.cues.push_back({unsigned(std::clamp(std::fmod(time_ms_, double(effect.duration_ms)), 0.0, double(effect.duration_ms))), cues_.front().first});
        changed = true;
      }
      ImGui::EndDisabled();
      item_tooltip("Adds a sound at the moment that is shown. Drag its mark in the timeline to move it.");
    }
    return changed;
  }

  // The milliseconds the timeline shows. The longest duration stands for an effect without an end; of that one it
  // shows the start: every layer and sound begins, and the first particles live and die.
  unsigned EffectEditor::timeline_length() {
    const auto effect = common();
    if(effect.duration_ms < unsigned(vfx_duration_limit)) return effect.duration_ms;
    unsigned length = 5000;
    for(size_t i = 0; i < layer_count(); ++i) {
      const auto layer = row(i);
      const unsigned end = layer.start_ms + layer.length_ms;
      length = std::max(length, (end < effect.duration_ms ? end : layer.start_ms) + layer.life_ms);
    }
    for(const auto &cue : effect.cues) length = std::max(length, cue.at_ms);
    return std::min(length, effect.duration_ms);
  }

  bool EffectEditor::draw_timeline(float height, const EffectAssets &assets) {
    auto effect = common();
    bool changed = false;
    const auto &style = ImGui::GetStyle();
    if(height > 0) ImGui::BeginChild("timeline", {0, height}, ImGuiChildFlags_Borders);
    const bool full = layer_count() >= layer_limit();
    ImGui::BeginDisabled(full);
    if(compact_button("Add layer...")) ImGui::OpenPopup("Add layer");
    ImGui::EndDisabled();
    if(full) item_tooltip("An effect can have %zu layers.", layer_limit());
    if(ImGui::BeginPopup("Add layer")) {
      if(draw_add_layer(assets)) {
        selected_layer = layer_count() - 1;
        changed = true;
        ImGui::CloseCurrentPopup();
      }
      ImGui::EndPopup();
    }
    const bool any = layer_count() != 0;
    ImGui::BeginDisabled(!any || full);
    toolbar_next("Duplicate");
    if(compact_button("Duplicate")) {
      copy_layer(selected_layer);
      selected_layer = layer_count() - 1;
      changed = true;
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!any || selected_layer == 0);
    toolbar_next("Up");
    if(compact_button("Up")) {
      swap_layers(selected_layer, selected_layer - 1);
      --selected_layer;
      changed = true;
    }
    item_tooltip("%s", order_hint());
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!any || selected_layer + 1 >= layer_count());
    toolbar_next("Down");
    if(compact_button("Down")) {
      swap_layers(selected_layer, selected_layer + 1);
      ++selected_layer;
      changed = true;
    }
    item_tooltip("%s", order_hint());
    ImGui::EndDisabled();
    ImGui::BeginDisabled(!any);
    toolbar_next("Remove layer");
    if(compact_button("Remove layer")) {
      erase_layer(selected_layer);
      selected_layer = layer_count() ? std::min(selected_layer, layer_count() - 1) : 0;
      changed = true;
    }
    ImGui::EndDisabled();

    const double length = timeline_length(), duration = effect.duration_ms;
    timeline_.milliseconds = true;
    timeline_.length = float(length * .001);
    timeline_.time = float(std::min(repeats() && timeline_.loop ? std::fmod(time_ms_, duration) : time_ms_, length) * .001);
    const bool was_playing = timeline_.playing;
    ImGui::BeginDisabled(!problem_.empty() || !authoring_error_.empty());
    const auto bar = draw_preview_timeline("playback", timeline_);
    if(length < duration) item_tooltip("This effect has no end. The timeline shows its first %.0f ms; it plays on after that.", length);
    ImGui::EndDisabled();
    if(timeline_.playing && !was_playing) play(true);
    if(bar.moved || bar.step) {
      timeline_.playing = false;
      time_ms_ = bar.moved ? double(timeline_.time) * 1000 : std::clamp(std::min(time_ms_, duration) + bar.step * 1000.0 / 60, 0.0, duration);
      request_frame();
    }

    // Bars line up with the slider above them.
    const float left = ImGui::GetCursorScreenPos().x, row_height = ImGui::GetFrameHeight();
    const float track = bar.track_x, width = bar.track_width, names = track - left - style.ItemSpacing.x - style.GrabMinSize;
    const auto at = [&](double ms) { return track + width * float(std::clamp(ms / length, 0.0, 1.0)); };
    // Where the mark under the mouse goes, measured from where it was picked up.
    const auto dragged = [&](unsigned value, unsigned last) {
      if(ImGui::IsItemActivated()) drag_from_ms_ = value;
      const double by = double(ImGui::GetMouseDragDelta(ImGuiMouseButton_Left).x) / std::max(1.0, double(width)) * length;
      return ImGui::IsItemActive() && by != 0 ? unsigned(std::clamp(drag_from_ms_ + by, 0.0, double(last)) + .5) : value;
    };
    auto &draw = *ImGui::GetWindowDrawList();
    const auto edge = ImGui::GetColorU32(ImGuiCol_Border);
    const float rows_top = ImGui::GetCursorScreenPos().y;
    for(size_t i = 0; i < layer_count(); ++i) {
      ImGui::PushID(int(i));
      const auto layer = row(i);
      const ImVec2 start = ImGui::GetCursorScreenPos();
      const bool selected = i == selected_layer;
      std::string buffer;
      const char *shown = fit_text(layer.name.c_str(), names - style.FramePadding.x * 2, buffer);
      if(ImGui::Selectable("##name", selected, ImGuiSelectableFlags_None, {names, row_height})) selected_layer = i;
      if(ImGui::IsItemFocused() && ImGui::GetIO().NavVisible) selected_layer = i;
      if(shown != layer.name.c_str()) item_tooltip("%s", layer.name.c_str());
      draw.AddText({start.x + style.FramePadding.x, start.y + style.FramePadding.y}, ImGui::GetColorU32(ImGuiCol_Text), shown);
      const float top = start.y + row_height * .2f, bottom = start.y + row_height * .8f;
      draw.AddLine({track, start.y + row_height * .5f}, {track + width, start.y + row_height * .5f}, edge);
      const auto color = ImGui::GetColorU32(selected ? ImGuiCol_SliderGrabActive : ImGuiCol_SliderGrab, selected ? 1.0f : .6f);
      for(double from = layer.start_ms; from < length; from += layer.repeat_ms) {
        const float a = at(from), b = std::max(a + 3, at(from + layer.length_ms));
        draw.AddRectFilled({a, top}, {b, bottom}, color, style.FrameRounding);
        if(!layer.repeat_ms || layer.repeat_ms * width < length * 4) break;
      }
      ImGui::SetCursorScreenPos({at(layer.start_ms), start.y});
      ImGui::SetNextItemAllowOverlap();
      ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
      ImGui::InvisibleButton("##bar", {std::max(row_height * .5f, at(layer.start_ms + layer.length_ms) - at(layer.start_ms)), row_height});
      ImGui::PopItemFlag();
      if(ImGui::IsItemActivated()) selected_layer = i;
      if(ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
      if(const auto next = dragged(layer.start_ms, effect.duration_ms - 1); next != layer.start_ms) {
        layer_start(i) = next;
        changed = true;
      }
      item_tooltip("Starts at %u ms. Drag to move it.", layer.start_ms);
      ImGui::SetCursorScreenPos({left, start.y + row_height + 1});
      ImGui::PopID();
    }
    if(!any) wrapped_hint("An effect is made of layers. Add the first one.");
    {
      const ImVec2 start = ImGui::GetCursorScreenPos();
      if(ImGui::Selectable("##sounds", false, ImGuiSelectableFlags_None, {names, row_height})) show_sounds_ = true;
      item_tooltip("Show the sounds in the settings");
      draw.AddText({start.x + style.FramePadding.x, start.y + style.FramePadding.y}, ImGui::GetColorU32(ImGuiCol_TextDisabled), "Sounds");
      draw.AddLine({track, start.y + row_height * .5f}, {track + width, start.y + row_height * .5f}, edge);
      const float half = row_height * .28f;
      for(size_t i = 0; i < effect.cues.size(); ++i) {
        auto &cue = effect.cues[i];
        const ImVec2 centre{at(cue.at_ms), start.y + row_height * .5f};
        ImGui::PushID(int(i));
        ImGui::SetCursorScreenPos({centre.x - half, centre.y - half});
        ImGui::SetNextItemAllowOverlap();
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::InvisibleButton("##cue", {half * 2, half * 2});
        ImGui::PopItemFlag();
        if(ImGui::IsItemActivated()) show_sounds_ = true;
        if(const auto next = dragged(cue.at_ms, effect.duration_ms); next != cue.at_ms) {
          cue.at_ms = next;
          changed = true;
        }
        item_tooltip("%s at %u ms. Drag to move it.", cue.cue.c_str(), cue.at_ms);
        draw.AddQuadFilled({centre.x - half, centre.y}, {centre.x, centre.y - half}, {centre.x + half, centre.y}, {centre.x, centre.y + half},
                           ImGui::GetColorU32(ImGuiCol_PlotHistogram));
        ImGui::PopID();
      }
      const float now = at(double(timeline_.time) * 1000);
      draw.AddLine({now, rows_top}, {now, start.y + row_height}, ImGui::GetColorU32(ImGuiCol_Text, .5f));
      ImGui::SetCursorScreenPos({left, start.y + row_height});
      ImGui::Dummy({0, 0});
    }
    if(height > 0) ImGui::EndChild();
    return changed;
  }

  bool EffectEditor::draw(std::string &source, const EffectAssets &assets) {
    draw_frame_ = ImGui::GetFrameCount();
    if(needs_parse_) parse(source);
    if(!parse_error_.empty()) {
      ImGui::TextWrapped("%s Select Show Text to repair the effect file.", parse_error_.c_str());
      return false;
    }
    bool apply_now = false;
    if(!authoring_error_.empty()) {
      ImGui::TextWrapped("%s The view still shows the last valid effect. Correct the value or discard the change.", authoring_error_.c_str());
      apply_now = compact_button("Try again");
      ImGui::SameLine();
      if(compact_button("Discard change")) {
        parse(source);
        return false;
      }
    }
    for(const auto *message : {&problem_, &playback_error_}) if(!message->empty()) ImGui::TextWrapped("%s", message->c_str());
    if(!problem_.empty() && compact_button("Read the files again")) read_files();
    advance(assets);

    const auto &style = ImGui::GetStyle();
    const float font = ImGui::GetFontSize(), frame = ImGui::GetFrameHeight();
    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float rows = float(layer_count() + 1) * (frame + 1) + frame * 2 + style.ItemSpacing.y * 3 + style.WindowPadding.y * 2;
    bool changed = false;
    const auto view = [&](ImVec2 size) { draw_view(float(time_ms_), std::exchange(restart_, false), size); };
    if(available.x >= font * 50 && available.y >= font * 17) {
      const float below = std::min(rows, available.y * .45f), above = available.y - below - style.ItemSpacing.y;
      const float settings = std::clamp(available.x * .34f, font * 20, font * 32);
      ImGui::BeginChild("view", {available.x - settings - style.ItemSpacing.x, above});
      view(ImGui::GetContentRegionAvail());
      ImGui::EndChild();
      ImGui::SameLine();
      ImGui::BeginChild("settings", {0, above}, ImGuiChildFlags_Borders);
      changed |= draw_settings(assets);
      ImGui::EndChild();
      changed |= draw_timeline(below, assets);
    } else {
      // Too small for columns: everything below each other in one scrolling list, so that the view keeps its size.
      ImGui::BeginChild("stacked", {0, 0});
      view({ImGui::GetContentRegionAvail().x, std::clamp(available.y * .45f, font * 11, font * 22)});
      changed |= draw_timeline(0, assets);
      changed |= draw_settings(assets);
      ImGui::EndChild();
    }

    // Visual edits are committed as one Undo step per gesture, not per frame. `pending_active_` remembers which widget
    // made the edit; a commit happens when that widget is released (the active ID moved on), or on a frame with a
    // change that is not part of an ongoing drag or typing session (no active widget, or Enter).
    const auto active = ImGui::GetActiveID();
    const bool released = pending_active_ && active != pending_active_;
    if(changed) {
      visual_pending_ = true;
      pending_active_ = active;
    }
    if(!visual_pending_ || (!apply_now && !released && (!changed || (active && !ImGui::IsKeyPressed(ImGuiKey_Enter))))) return false;
    pending_active_ = 0;
    settle();
    try {
      auto text = write();
      check(text);
      const bool edited = text != source;
      if(edited) {
        push_history(undo_, source);
        redo_.clear();
      }
      load_cues();
      problem_ = !audio_error_.empty() ? audio_error_ : apply();
      // The effect is played again up to this moment, so leave out rounds that no longer matter.
      if(const double length = common().duration_ms, settled = std::ceil(20000 / length) * length; repeats() && time_ms_ > settled + length)
        heard_ms_ = time_ms_ = settled + std::fmod(time_ms_, length);
      authoring_error_.clear();
      visual_pending_ = false;
      restart_ = true;
      request_frame();
      source = std::move(text);
      return edited;
    } catch(const std::exception &error) {
      authoring_error_ = error.what();
      return false;
    }
  }
}
