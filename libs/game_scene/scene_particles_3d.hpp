#pragma once
// Private to BlitScene3D: the ParticleEmitter3D components of one prepared scene. The effects themselves
// are ParticleEffect3D (libs/three_d/particles_3d.hpp); this only connects them to components and poses.

#include "three_d_components.hpp"
#include "../three_d/particles_3d.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace sdk::detail {
BLIT3D_VARIANT_BEGIN
  struct SceneEmitter3D {
    // Index into the prepared objects.
    uint32_t object = 0;
    // The live component as last read and validated.
    ParticleEmitter3D value{};
    ParticleEffect3D effect{};
    // Milliseconds a finished single play has rested in an editor preview.
    uint32_t rested_ms = 0;
  };

  class SceneParticles3D {
  public:
    std::vector<SceneEmitter3D> emitters;
    // Draws over warped frames. Without threads nothing is warped and it stays empty.
    ParticlePainter3D painter;

    bool empty() const noexcept { return emitters.empty(); }

    // Allocates one emitter's pool. Room is kept for the preset's own amount, so code can turn a quiet
    // effect up later.
    bool add(uint32_t object, const ParticleEmitter3D &value) {
      auto roomy = to_particle_settings3d(value);
      roomy.amount = std::max(roomy.amount, 1.0f);
      emitters.emplace_back();
      auto &emitter = emitters.back();
      emitter.object = object;
      emitter.value = value;
      return emitter.effect.prepare(particle_recipe3d(roomy)) && emitter.effect.set_recipe(particle_recipe3d(to_particle_settings3d(value)));
    }
    size_t capacity() const noexcept {
      size_t total = 0;
      for(const auto &emitter : emitters) total += emitter.effect.capacity();
      return total;
    }

    // Starts an emitter with its scene. A steady effect is already burning when the scene appears.
    void start(SceneEmitter3D &emitter, const Affine3D &pose, bool warm) noexcept {
      const auto recipe = particle_recipe3d(to_particle_settings3d(emitter.value));
      const bool steady = recipe.loop && !recipe.layers[0].burst_every_ms;
      emitter.effect.start(clock_, pose, emitter.value.seed, warm && steady ? uint32_t(recipe.layers[0].life_ms.max) : 0);
      // A later burst still needs the effect to have been started.
      if(!emitter.value.enabled) emitter.effect.stop(true);
    }
    // Follows a changed component.
    void change(SceneEmitter3D &emitter, const ParticleEmitter3D &live, const Affine3D &pose) noexcept {
      const ParticleEmitter3D before = emitter.value;
      emitter.value = live;
      emitter.effect.set_recipe(particle_recipe3d(to_particle_settings3d(live)));
      if(live.preset != before.preset || live.seed != before.seed) start(emitter, pose, false);
      else if(live.enabled == before.enabled) return;
      else if(!live.enabled) emitter.effect.stop();
      else {
        emitter.effect.set_pose(pose);
        emitter.effect.burst();
      }
    }
    // One fixed step. `pose_of(object)` returns the world pose, or null for an entity that is gone.
    template<class PoseOf> void step(uint32_t ms, PoseOf &&pose_of) noexcept {
      clock_ += ms;
      for(auto &emitter : emitters) {
        const Affine3D *pose = pose_of(emitter.object);
        if(!pose) {
          emitter.effect.stop(true);
          continue;
        }
        emitter.effect.set_pose(*pose);
        emitter.effect.update(clock_);
        // burst() on a switched-off loop plays only its burst.
        if(!emitter.value.enabled && emitter.value.loop) emitter.effect.stop();
      }
    }
    // Plays single effects again after a pause, so an author sees what was changed.
    void replay(uint32_t ms) noexcept {
      constexpr uint32_t pause_ms = 600;
      for(auto &emitter : emitters) {
        if(emitter.effect.playing() || !emitter.value.enabled) {
          emitter.rested_ms = 0;
          continue;
        }
        emitter.rested_ms += ms;
        if(emitter.rested_ms >= pause_ms) emitter.effect.burst();
      }
    }
    // Appends the particles of every emitter `shown(object)` accepts; carried(object) says whether the player holds
    // it. Never grows a reserved list.
    template<class Shown, class Carried> void collect(std::vector<Particle3DValue> &output, Shown &&shown, Carried &&carried) const {
      for(const auto &emitter : emitters) {
        const size_t count = emitter.effect.active_count();
        if(!count || !shown(emitter.object)) continue;
        const size_t at = output.size();
        output.resize(at + count);
        emitter.effect.write(output.data() + at, count);
        if(carried(emitter.object)) for(size_t i = at; i < at + count; ++i) output[i].held_in_front = true;
      }
    }
    void count(uint32_t &alive, uint32_t &dropped) const noexcept {
      alive = dropped = 0;
      for(const auto &emitter : emitters) {
        alive += uint32_t(emitter.effect.active_count());
        dropped += emitter.effect.dropped();
      }
    }

  private:
    uint32_t clock_ = 0;
  };
BLIT3D_VARIANT_END
}
