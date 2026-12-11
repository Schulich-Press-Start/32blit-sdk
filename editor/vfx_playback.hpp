#pragma once

#include "../libs/game_scene/particle_draw.hpp"
#include <vector>

namespace editor {
  /// @brief Emitter state and effect time for previewing one .vfx.json the way sdk::Vfx plays it. Shared by the
  /// VFX tab and the 2D scene viewport; each draws what visit() reports with its own renderer.
  class VfxPlayback {
  public:
    /// @brief Make room ahead of playback so later bind() calls within these pools do not allocate.
    /// @param effect Recipe whose layer count and particle capacities to reserve.
    void reserve(const sdk::detail::VfxDescriptor &effect) {
      if(emitters_.size() < effect.layers.size()) {
        emitters_.resize(effect.layers.size());
        started_.resize(effect.layers.size());
      }
      for(size_t i = 0; i < effect.layers.size(); ++i)
        if(const auto &particles = effect.layers[i].particles) emitters_[i].reserve(particles->capacity);
    }

    /// @brief Use the recipes of `effect` and rewind. Allocates only beyond the reserved pools.
    /// @param effect Recipe to play; keep it alive and unchanged while using this playback.
    /// @return false when a particle recipe is invalid.
    bool bind(const sdk::detail::VfxDescriptor &effect) {
      reserve(effect);
      layers_ = effect.layers.size();
      for(size_t i = 0; i < layers_; ++i) {
        emitters_[i].stop(true);
        if(const auto &particles = effect.layers[i].particles; particles && !emitters_[i].prepare(*particles)) return false;
      }
      rewind();
      return true;
    }

    /// @brief Clear every particle and go back to effect time 0.
    void rewind() {
      for(auto &emitter : emitters_) emitter.stop(true);
      std::fill(started_.begin(), started_.end(), uint8_t(0));
      time_ = 0;
    }

    /// @brief Advance to `time` ms of effect time, rewinding first when it goes backwards. Particle layers start at
    /// their start_ms from `origin` plus the layer offset, with sdk::Vfx's seed mixing; the origin moves later births.
    /// @param effect The bound recipe.
    /// @param time Effect time in milliseconds.
    /// @param origin Effect position in world pixels.
    /// @param seed Start seed; 1 keeps each layer's authored seed.
    /// @param emit false stops births while live particles drain.
    void seek(const sdk::detail::VfxDescriptor &effect, unsigned time, blit::Vec2 origin, uint32_t seed = 1, bool emit = true) {
      if(time < time_) rewind();
      for(size_t i = 0; i < layers_; ++i) {
        const auto &layer = effect.layers[i];
        if(!layer.particles || time < layer.start_ms) continue;
        auto &emitter = emitters_[i];
        const blit::Vec2 layer_origin(origin.x + float(layer.x), origin.y + float(layer.y));
        if(!started_[i]) {
          emitter.start(layer.start_ms, layer_origin, layer.seed ^ ((seed - 1u) * 0x9e3779b9u));
          started_[i] = 1;
        }
        emitter.set_origin(layer_origin);
        if(!emit) emitter.stop(false);
        emitter.update(time);
        if(time >= effect.duration_ms) emitter.stop(true);
      }
      time_ = time;
    }

    /// @brief Visit what is visible at the last seek, back to front in authored layer order.
    /// @param effect The bound recipe.
    /// @param clips Resolved clip per layer, or null for a static cell.
    /// @param sprite Called as sprite(layer_index, cell) for an ordinary sprite layer (top-left at the layer offset).
    /// @param particle Called as particle(layer_index, particle, cell) per particle and streak copy (centred).
    template<class Sprite, class Particle>
    void visit(const sdk::detail::VfxDescriptor &effect, const std::vector<const sdk::detail::VfxAnimation *> &clips,
               Sprite sprite, Particle particle) const {
      if(time_ >= effect.duration_ms) return;
      for(size_t i = 0; i < layers_; ++i) {
        const auto &layer = effect.layers[i];
        if(time_ < layer.start_ms) continue;
        if(layer.particles) {
          sdk::detail::for_each_vfx_particle(layer, emitters_[i], clips[i],
                                             [&](const blit::Particle &p, unsigned cell) { particle(i, p, cell); });
        } else sprite(i, sdk::detail::vfx_layer_cell(layer, clips[i], time_));
      }
    }

    /// @brief Count live particles.
    /// @return Particles alive across all layers.
    size_t live_particles() const {
      size_t alive = 0;
      for(size_t i = 0; i < layers_; ++i) alive += emitters_[i].active_count();
      return alive;
    }

    /// @brief Effect time of the last seek.
    /// @return Milliseconds.
    unsigned time() const { return time_; }

  private:
    std::vector<blit::ParticleEmitter> emitters_;
    std::vector<uint8_t> started_;
    size_t layers_ = 0;
    unsigned time_ = 0;
  };
}
