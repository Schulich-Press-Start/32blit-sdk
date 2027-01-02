#pragma once
// What 2D and 3D effect files share: how fields are read and written, sound cues and the timeline. The recipes
// differ, because one counts in pixels and the other in metres.

#include "engine/particle_core.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace sdk::detail {
  inline constexpr int vfx_duration_limit = 3600000;
  inline constexpr unsigned vfx_cell_limit = 2048u * 2048u - 1;
  inline constexpr unsigned vfx_cue_limit = 256;
  inline constexpr int vfx_text_limit = 256 * 1024;

  inline bool vfx_has_suffix(std::string_view path, std::string_view suffix) {
    return path.size() > suffix.size() && path.substr(path.size() - suffix.size()) == suffix;
  }

  inline bool vfx_label(std::string_view text) {
    return !text.empty() && text.size() <= 256 && text.find_first_not_of(' ') != text.npos &&
      std::none_of(text.begin(), text.end(), [](unsigned char c) { return c < 32 || c == 127; });
  }

  inline bool vfx_relative_path(std::string_view path) {
    if(path.empty() || path.size() > 1024 || path.find_first_of(":\\") != path.npos ||
       std::any_of(path.begin(), path.end(), [](unsigned char c) { return c < 32 || c == 127; })) return false;
    for(;;) {
      const auto slash = path.find('/');
      const auto part = path.substr(0, slash);
      if(part.empty() || part == "." || part == ".." || part.back() == '.' || part.back() == ' ') return false;
      if(slash == path.npos) return true;
      path.remove_prefix(slash + 1);
    }
  }

  inline const std::string &vfx_text(const nlohmann::json &object, const char *key) {
    const auto it = object.find(key);
    if(it == object.end() || !it->is_string()) throw std::runtime_error(std::string("Expected text for '") + key + "'.");
    return it->get_ref<const std::string &>();
  }

  inline int vfx_integer(const nlohmann::json &object, const char *key, int min, int max, bool optional = false) {
    const auto it = object.find(key);
    if(it == object.end() && optional) return 0;
    if(it != object.end() && it->is_number_integer() &&
       (!it->is_number_unsigned() || it->get<uint64_t>() <= static_cast<uint64_t>(max))) {
      const auto value = it->get<int64_t>();
      if(value >= min && value <= max) return static_cast<int>(value);
    }
    throw std::runtime_error(std::string("Expected '") + key + "' to be an integer from " +
                             std::to_string(min) + " to " + std::to_string(max) + ".");
  }

  inline uint32_t vfx_seed(const nlohmann::json &seed) {
    if(!seed.is_number_integer() || seed.get<double>() < 0 || seed.get<double>() > std::numeric_limits<uint32_t>::max())
      throw std::runtime_error("Expected a seed from 0 to 4294967295.");
    return seed.get<uint32_t>();
  }

  /// Reads the optional fields of one object. A missing field keeps the value it has; errors name `owner`.
  class EffectFields {
  public:
    using Json = nlohmann::json;
    EffectFields(const Json &json, std::string owner) : json_(json), owner_(std::move(owner)) {}

    /// Rejects misspelled keys instead of silently ignoring a setting.
    void only(std::initializer_list<const char *> keys) const {
      if(!json_.is_object()) throw std::runtime_error("Expected an object for " + owner_ + ".");
      for(auto it = json_.begin(); it != json_.end(); ++it)
        if(std::none_of(keys.begin(), keys.end(), [&](const char *key) { return it.key() == key; }))
          throw std::runtime_error("Unknown " + owner_ + " field '" + it.key() + "'.");
    }
    bool has(const char *key) const { return json_.contains(key); }
    bool is(const char *key, const char *word) const {
      const auto it = json_.find(key);
      return it != json_.end() && *it == word;
    }
    EffectFields object(const char *key) const { return {json_.at(key), name(key)}; }

    void integer(const char *key, uint32_t &out) const {
      const auto it = json_.find(key);
      if(it == json_.end()) return;
      if(!it->is_number_integer() || it->get<double>() < 0 || it->get<double>() > std::numeric_limits<uint32_t>::max())
        throw std::runtime_error("Expected nonnegative integer for " + name(key) + ".");
      out = it->get<uint32_t>();
    }
    void number(const char *key, float &out) const {
      if(const auto it = json_.find(key); it != json_.end()) out = scalar(*it, key);
    }
    /// The same with limits, which the error names.
    void integer(const char *key, uint32_t &out, uint32_t min, uint32_t max) const {
      integer(key, out);
      if(has(key) && (out < min || out > max))
        throw std::runtime_error("Expected " + name(key) + " from " + std::to_string(min) + " to " + std::to_string(max) + ".");
    }
    void number(const char *key, float &out, float min, float max) const {
      number(key, out);
      if(has(key)) limit(key, out, min, max);
    }
    void range(const char *key, blit::ParticleRange &out, float min, float max) const {
      range(key, out);
      if(!has(key)) return;
      limit(key, out.min, min, max);
      limit(key, out.max, min, max);
      if(out.min > out.max) throw std::runtime_error("Expected the smaller number first in " + name(key) + ".");
    }
    void flag(const char *key, bool &out) const {
      const auto it = json_.find(key);
      if(it == json_.end()) return;
      if(!it->is_boolean()) throw std::runtime_error("Expected true or false for " + name(key) + ".");
      out = it->get<bool>();
    }
    /// The position of a word in `words`; `fallback` without the field.
    uint32_t word(const char *key, std::initializer_list<const char *> words, uint32_t fallback) const {
      const auto it = json_.find(key);
      if(it == json_.end()) return fallback;
      uint32_t i = 0;
      std::string choices;
      for(const char *word : words) {
        if(*it == word) return i;
        choices += (i++ ? ", " : "") + std::string(word);
      }
      throw std::runtime_error("Choose one of these for " + name(key) + ": " + choices + ".");
    }
    /// One number for each of `out`.
    void numbers(const char *key, std::initializer_list<float *> out) const {
      const auto it = json_.find(key);
      if(it == json_.end()) return;
      if(!it->is_array() || it->size() != out.size())
        throw std::runtime_error("Expected " + std::string(out.size() == 2 ? "two" : "three") + " numbers for " + name(key) + ".");
      size_t i = 0;
      for(float *value : out) *value = scalar((*it)[i++], key);
    }
    void range(const char *key, blit::ParticleRange &out) const { numbers(key, {&out.min, &out.max}); }
    void color(const char *key, blit::ParticleColor &out) const {
      const auto it = json_.find(key);
      if(it == json_.end()) return;
      const auto byte = [](const Json &value) { return value.is_number_integer() && value.get<double>() >= 0 && value.get<double>() <= 255; };
      if(!it->is_array() || it->size() != 4 || !std::all_of(it->begin(), it->end(), byte))
        throw std::runtime_error("Expected RGBA bytes for " + name(key) + ".");
      out = {(*it)[0].get<uint8_t>(), (*it)[1].get<uint8_t>(), (*it)[2].get<uint8_t>(), (*it)[3].get<uint8_t>()};
    }
    /// Calls each(entry) for every object of an optional list.
    template<class Each> void list(const char *key, size_t limit, Each &&each) const {
      const auto it = json_.find(key);
      if(it == json_.end()) return;
      if(!it->is_array() || it->size() > limit)
        throw std::runtime_error("Expected up to " + std::string(limit == 4 ? "four" : "three") + " entries for " + name(key) + ".");
      for(const auto &entry : *it) each(EffectFields(entry, name(key)));
    }
    /// Colours between birth and end.
    template<size_t Limit> void color_stops(blit::ParticleColorStop (&stops)[Limit], uint32_t &count) const {
      list("color_stops", Limit, [&](const EffectFields &entry) {
        entry.only({"at", "color"});
        if(!entry.has("at") || !entry.has("color")) throw std::runtime_error("Each " + entry.owner_ + " entry needs 'at' and 'color'.");
        auto &stop = stops[count++];
        entry.number("at", stop.at);
        entry.color("color", stop.color);
      });
    }

  private:
    std::string name(const char *key) const { return owner_ + "." + key; }
    void limit(const char *key, float value, float min, float max) const {
      if(value >= min && value <= max) return;
      const auto text = [](float number) { return std::to_string(int(number)); };
      throw std::runtime_error("Expected " + name(key) + " from " + text(min) + " to " + text(max) + ".");
    }
    float scalar(const Json &value, const char *key) const {
      if(!value.is_number()) throw std::runtime_error("Expected finite number for " + name(key) + ".");
      const auto number = value.get<double>();
      if(!std::isfinite(number) || std::abs(number) > 1e9) throw std::runtime_error("Invalid " + name(key) + ".");
      return float(number);
    }
    const Json &json_;
    std::string owner_;
  };

  inline nlohmann::json effect_range_json(blit::ParticleRange range) { return {range.min, range.max}; }
  inline nlohmann::json effect_color_json(blit::ParticleColor color) { return {color.r, color.g, color.b, color.a}; }
  inline nlohmann::json effect_stops_json(const blit::ParticleColorStop *stops, uint32_t count) {
    auto json = nlohmann::json::array();
    for(uint32_t i = 0; i < count; ++i) json.push_back({{"at", stops[i].at}, {"color", effect_color_json(stops[i].color)}});
    return json;
  }

  struct VfxCue { unsigned at_ms; std::string cue; };

  /// Reads `audio` and `cues` into an effect that already has its duration.
  template<class Effect> void read_vfx_cues(const nlohmann::json &json, Effect &effect) {
    if(json.contains("audio")) {
      effect.audio = vfx_text(json, "audio");
      if(!vfx_relative_path(effect.audio) || !vfx_has_suffix(effect.audio, ".audio.json"))
        throw std::runtime_error("Choose a project-relative .audio.json cue descriptor.");
    }
    const auto cues = json.find("cues");
    if(cues == json.end()) return;
    if(!cues->is_array() || cues->size() > vfx_cue_limit) throw std::runtime_error("Expected up to 256 audio cue bindings.");
    if(!cues->empty() && effect.audio.empty()) throw std::runtime_error("Choose an audio descriptor before binding cues.");
    effect.cues.reserve(cues->size());
    for(const auto &entry : *cues) {
      try {
        if(!entry.is_object()) throw std::runtime_error("Expected an audio cue binding object.");
        VfxCue cue{static_cast<unsigned>(vfx_integer(entry, "at_ms", 0, static_cast<int>(effect.duration_ms))), vfx_text(entry, "cue")};
        if(cue.cue.empty() || cue.cue.find('\0') != cue.cue.npos) throw std::runtime_error("Choose a cue ID.");
        effect.cues.push_back(std::move(cue));
      } catch(const std::exception &error) {
        throw std::runtime_error("Cue " + std::to_string(effect.cues.size() + 1) + ": " + error.what());
      }
    }
  }

  /// Writes what read_vfx_cues() reads.
  template<class Effect> void write_vfx_cues(nlohmann::json &json, const Effect &effect) {
    auto &cues = json["cues"] = nlohmann::json::array();
    for(const auto &[at_ms, cue] : effect.cues) cues.push_back({{"at_ms", at_ms}, {"cue", cue}});
    if(!effect.audio.empty()) json["audio"] = effect.audio;
  }

  /// The clock of a playing effect and its sound cues. An effect has `duration_ms` and `cues`.
  /// Prepared outside playback. Sorting indices preserves authored order for simultaneous cues.
  class VfxTimeline {
  public:
    void reserve(size_t cues) { order_.reserve(cues); }
    size_t storage_byte_cost() const { return order_.capacity() * sizeof(size_t); }
    template<class Effect> void prepare(const Effect &effect) {
      duration_ = effect.duration_ms;
      order_.resize(effect.cues.size());
      std::iota(order_.begin(), order_.end(), size_t(0));
      std::sort(order_.begin(), order_.end(), [&](size_t a, size_t b) {
        const auto first = effect.cues[a].at_ms, second = effect.cues[b].at_ms;
        return first < second || (first == second && a < b);
      });
      stop();
    }

    void start(uint32_t now) {
      previous_ = now;
      elapsed_ = 0;
      next_ = 0;
      playing_ = true;
    }

    template<class Effect, class Play>
    void update(uint32_t now, const Effect &effect, Play play) {
      if(!playing_) return;
      // Also correct across the engine timestamp's uint32_t wrap.
      const uint32_t delta = now - previous_;
      // Ignore a stale timestamp rather than jumping to the end.
      if(delta > UINT32_MAX / 2) return;
      previous_ = now;
      elapsed_ += std::min<unsigned>(delta, duration_ - elapsed_);
      while(next_ < order_.size() && effect.cues[order_[next_]].at_ms <= elapsed_)
        play(effect.cues[order_[next_++]].cue);
      if(elapsed_ == duration_) stop();
    }

    void stop() { playing_ = false; }
    bool playing() const { return playing_; }
    bool playing_at(uint32_t now) const {
      if(!playing_) return false;
      const uint32_t delta = now - previous_;
      return delta > UINT32_MAX / 2 || delta < duration_ - elapsed_;
    }
    unsigned elapsed() const { return elapsed_; }

  private:
    std::vector<size_t> order_;
    size_t next_ = 0;
    unsigned elapsed_ = 0, duration_ = 0;
    uint32_t previous_ = 0;
    bool playing_ = false;
  };
}
