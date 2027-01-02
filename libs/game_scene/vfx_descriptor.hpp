#pragma once

#include "../world/sprite_clips.hpp"
#include "particle_descriptor.hpp"
#include <optional>

namespace sdk::detail {
  inline constexpr int vfx_position_limit = 32768;
  inline constexpr unsigned vfx_layer_limit = 64;

  /// Particle layers only: each particle also draws copies of itself trailing back along its velocity, one per
  /// whole pixel of `speed * ms / 1000` (at most `max_length`), fading from the particle's alpha to
  /// `tail_alpha / 255` of it at the far end. Off while `ms` is 0.
  struct VfxStreak { unsigned ms = 0, max_length = 0, tail_alpha = 255; };

  /// Particle layers without a sprite draw each particle as up to four filled circles, in order: radius
  /// `int(size * scale)` pixels (0 is a single pixel) in the particle's colour, its alpha scaled by `alpha / 255`.
  struct VfxDisc { float scale = 1; unsigned alpha = 255; };
  inline constexpr unsigned vfx_disc_limit = 4;

  struct VfxLayer {
    std::string sprite, clip;
    unsigned cell = 0, start_ms = 0, clip_offset_ms = 0;
    int x = 0, y = 0;
    std::optional<blit::ParticleConfig> particles;
    uint32_t seed = 1;
    VfxStreak streak;
    /// Nonzero for a disc layer, which has particles and no sprite, clip or cell.
    unsigned disc_count = 0;
    VfxDisc discs[vfx_disc_limit];
  };

  struct VfxDescriptor {
    std::string name, audio;
    unsigned duration_ms = 600;
    std::vector<VfxLayer> layers;
    std::vector<VfxCue> cues;
  };

  inline VfxDescriptor read_vfx_descriptor(const nlohmann::json &json) {
    if(!json.is_object()) throw std::runtime_error("Expected a VFX descriptor object.");
    VfxDescriptor effect;
    uint32_t particle_capacity = 0;
    effect.name = vfx_text(json, "name");
    if(!vfx_label(effect.name)) throw std::runtime_error("Enter an effect name (1–256 bytes, no control characters).");
    effect.duration_ms = vfx_integer(json, "duration_ms", 1, vfx_duration_limit);
    if(const auto layers = json.find("layers"); layers != json.end()) {
      if(!layers->is_array() || layers->size() > vfx_layer_limit) throw std::runtime_error("Expected up to 64 sprite layers.");
      effect.layers.reserve(layers->size());
      for(const auto &entry : *layers) {
        try {
          if(!entry.is_object()) throw std::runtime_error("Expected a sprite layer object.");
          VfxLayer layer;
          if(const auto discs = entry.find("discs"); discs != entry.end()) {
            if(entry.contains("sprite") || entry.contains("clip") || entry.contains("cell") || entry.contains("clip_offset_ms"))
              throw std::runtime_error("A disc layer has no sprite, clip or cell.");
            if(!entry.contains("particles")) throw std::runtime_error("Only a particle layer can draw discs.");
            if(!discs->is_array() || discs->empty() || discs->size() > vfx_disc_limit) throw std::runtime_error("Expected one to four discs.");
            for(const auto &value : *discs) {
              if(!value.is_object()) throw std::runtime_error("Expected a disc object.");
              for(auto it = value.begin(); it != value.end(); ++it)
                if(it.key() != "scale" && it.key() != "alpha") throw std::runtime_error("Unknown disc field '" + it.key() + "'.");
              auto &disc = layer.discs[layer.disc_count++];
              if(const auto scale = value.find("scale"); scale != value.end()) {
                if(!scale->is_number() || !(scale->get<double>() >= 0 && scale->get<double>() <= 1024))
                  throw std::runtime_error("Expected a disc scale from 0 to 1024.");
                disc.scale = scale->get<float>();
              }
              if(value.contains("alpha")) disc.alpha = vfx_integer(value, "alpha", 0, 255);
            }
          } else {
            layer.sprite = vfx_text(entry, "sprite");
            if(!vfx_relative_path(layer.sprite) || vfx_has_suffix(layer.sprite, ".sprite.json"))
              throw std::runtime_error("Choose a project-relative sprite stem without .sprite.json.");
            if(entry.contains("clip") == entry.contains("cell")) throw std::runtime_error("Choose either 'clip' or 'cell'.");
            if(entry.contains("clip")) {
              layer.clip = vfx_text(entry, "clip");
              if(layer.clip.empty() || layer.clip.find('\0') != layer.clip.npos) throw std::runtime_error("Choose a named sprite clip.");
              layer.clip_offset_ms = vfx_integer(entry, "clip_offset_ms", 0, vfx_duration_limit, true);
            } else {
              layer.cell = vfx_integer(entry, "cell", 0, vfx_cell_limit);
              if(entry.contains("clip_offset_ms")) throw std::runtime_error("Only a clip can have a clip offset.");
            }
          }
          layer.start_ms = vfx_integer(entry, "start_ms", 0, static_cast<int>(effect.duration_ms) - 1, true);
          layer.x = vfx_integer(entry, "x", -vfx_position_limit, vfx_position_limit, true);
          layer.y = vfx_integer(entry, "y", -vfx_position_limit, vfx_position_limit, true);
          if(const auto particles = entry.find("particles"); particles != entry.end()) {
            layer.particles = read_particle_config(*particles);
            particle_capacity += layer.particles->capacity;
            if(particle_capacity > 65536) throw std::runtime_error("Combined particle capacity must not exceed 65536.");
            if(const auto seed = entry.find("seed"); seed != entry.end()) {
              layer.seed = vfx_seed(*seed);
            }
          } else if(entry.contains("seed")) throw std::runtime_error("Only a particle layer can have a seed.");
          if(const auto streak = entry.find("streak"); streak != entry.end()) {
            if(!layer.particles) throw std::runtime_error("Only a particle layer can have a streak.");
            if(!streak->is_object()) throw std::runtime_error("Expected a streak object.");
            for(auto it = streak->begin(); it != streak->end(); ++it)
              if(it.key() != "ms" && it.key() != "max_length" && it.key() != "tail_alpha")
                throw std::runtime_error("Unknown streak field '" + it.key() + "'.");
            layer.streak.ms = vfx_integer(*streak, "ms", 1, 1000);
            layer.streak.max_length = vfx_integer(*streak, "max_length", 1, 64);
            if(streak->contains("tail_alpha")) layer.streak.tail_alpha = vfx_integer(*streak, "tail_alpha", 0, 255);
          }
          effect.layers.push_back(std::move(layer));
        } catch(const std::exception &error) {
          throw std::runtime_error("Layer " + std::to_string(effect.layers.size() + 1) + ": " + error.what());
        }
      }
    }
    read_vfx_cues(json, effect);
    return effect;
  }

  inline nlohmann::json write_vfx_descriptor(const VfxDescriptor &effect) {
    using Json = nlohmann::json;
    Json layers = Json::array();
    for(const auto &layer : effect.layers) {
      Json value = {{"x", layer.x}, {"y", layer.y}, {"start_ms", layer.start_ms}};
      if(layer.disc_count) {
        auto &discs = value["discs"] = Json::array();
        for(unsigned i = 0; i < layer.disc_count; ++i) discs.push_back({{"scale", layer.discs[i].scale}, {"alpha", layer.discs[i].alpha}});
      } else {
        value["sprite"] = layer.sprite;
        if(layer.clip.empty()) value["cell"] = layer.cell;
        else {
          value["clip"] = layer.clip;
          if(layer.clip_offset_ms) value["clip_offset_ms"] = layer.clip_offset_ms;
        }
      }
      if(layer.particles) {
        value["particles"] = write_particle_config(*layer.particles);
        value["seed"] = layer.seed;
      }
      if(layer.particles && layer.streak.ms)
        value["streak"] = {{"ms", layer.streak.ms}, {"max_length", layer.streak.max_length}, {"tail_alpha", layer.streak.tail_alpha}};
      layers.push_back(std::move(value));
    }
    Json value = {{"name", effect.name}, {"duration_ms", effect.duration_ms}, {"layers", std::move(layers)}};
    write_vfx_cues(value, effect);
    return value;
  }

  struct VfxGrid {
    unsigned width, height, columns, rows;
    unsigned count() const { return columns * rows; }
  };

  inline VfxGrid make_vfx_grid(const SpriteClips &sprite, unsigned width, unsigned height) {
    if(!width || !height || width % sprite.frame_width || height % sprite.frame_height)
      throw std::runtime_error("Frame dimensions must divide the PNG into complete cells.");
    const VfxGrid grid{sprite.frame_width, sprite.frame_height, width / sprite.frame_width, height / sprite.frame_height};
    for(const auto &[name, clip] : sprite.clips)
      for(const auto &frame : clip.frames)
        if(frame.cell >= grid.count()) throw std::runtime_error("Clip '" + name + "' has a cell outside the PNG.");
    return grid;
  }

  // Share one set of frame boundaries per referenced clip, not one copy per layer.
  class VfxAnimation {
  public:
    explicit VfxAnimation(const SpriteClip &clip) : clip_(clip), times_(clip.frames) {}

    unsigned cell_at(unsigned elapsed) const { return sprite_clip_cell_at(clip_, elapsed, &times_); }

  private:
    // Validated, nonempty clip owned by the cached SpriteClips.
    const SpriteClip &clip_;
    PreparedFrameTimes times_;
  };
  using VfxAnimations = std::map<std::string_view, VfxAnimation, std::less<>>;

  inline const VfxAnimation *vfx_clip(const VfxLayer &layer, const SpriteClips &sprite, const VfxGrid &grid,
                                       VfxAnimations &animations) {
    if(layer.clip.empty()) {
      if(layer.cell >= grid.count()) throw std::runtime_error("Cell is outside the PNG.");
      return nullptr;
    }
    const auto clip = sprite.clips.find(layer.clip);
    if(clip == sprite.clips.end()) throw std::runtime_error("No sprite clip named '" + layer.clip + "'.");
    return &animations.try_emplace(std::string_view(clip->first), clip->second).first->second;
  }

  inline unsigned vfx_layer_cell(const VfxLayer &layer, const VfxAnimation *clip, unsigned elapsed) {
    return clip ? clip->cell_at(elapsed - layer.start_ms + layer.clip_offset_ms) : layer.cell;
  }
}
