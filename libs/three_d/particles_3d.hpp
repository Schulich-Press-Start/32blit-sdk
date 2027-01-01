#pragma once
#include "affine_3d.hpp"
#include "environment_3d.hpp"
#include "particle_settings_3d.hpp"
#include <engine/particle_core.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

/// @file particles_3d.hpp
/// @brief 3D particles: fire, smoke, sparks, steam, explosions and your own recipes.
///
/// A scene needs none of this; give an entity a ParticleEmitter3D component instead. Without a scene:
///
///     sdk::ParticleEffect3D fire;
///     std::vector<sdk::Particle3DValue> drawn;
///
///     // Once, while loading:
///     fire.prepare(sdk::particle_recipe3d({sdk::ParticlePreset3D::Fire}));
///     drawn.resize(fire.capacity());
///     renderer->prepare_particles(drawn.size(), error);
///     fire.start(now, pose);
///
///     // In update():
///     fire.update(now);
///
///     // In render():
///     const size_t count = fire.write(drawn.data(), drawn.size());
///     renderer->set_particles(drawn.data(), count, error);
///     renderer->render(screen, error);

namespace sdk {

/// @brief One kind of particle in a recipe. Distances are in world units and times in milliseconds.
struct ParticleLayer3D {
  /// @brief What each particle looks like.
  ParticleShape3D shape = ParticleShape3D::Soft;
  /// @brief Particles born at once when the effect starts and at every burst().
  uint32_t burst = 0;
  /// @brief Repeat the burst this often while a looping effect plays; 0 never repeats it.
  uint32_t burst_every_ms = 0;
  /// @brief Particles born per second in between, 0 to 1000.
  float rate = 0;
  /// @brief Particles start inside a disc of this radius, flat on the emitter's x and z axes.
  float radius = 0;
  /// @brief Particles fly along the emitter's y axis, up to this many degrees to the side; 180 is every way.
  float spread = 15;
  /// @brief How long each particle lives, 1 to 60000.
  blit::ParticleRange life_ms{500, 1000};
  /// @brief Starting speed in units per second.
  blit::ParticleRange speed{1, 1};
  /// @brief Radius at birth.
  blit::ParticleRange size{.1f, .1f};
  /// @brief Radius at the end of life, as a multiple of the radius at birth.
  float end_size = 1;
  /// @brief Upward acceleration in the world, in units per second squared; negative falls.
  float lift = 0;
  /// @brief Share of the speed lost to the air per second, 0 to 100.
  float drag = 0;
  /// @brief Draw the particle as a streak as long as it flies in this time; 0 draws a dot.
  float streak_ms = 0;
  /// @brief How much a new particle shines, from 0 (covers what is behind it, like smoke) to 1 (only adds
  /// light, like fire).
  float glow = 0;
  /// @brief How much it shines at the end of its life.
  float end_glow = 0;
  /// @brief Colour and opacity at birth.
  blit::ParticleColor color;
  /// @brief Colour and opacity at the end of life.
  blit::ParticleColor end_color;
  /// @brief Entries of `stops` in use.
  uint32_t stop_count = 0;
  /// @brief Colours in between, in increasing `at` order.
  blit::ParticleColorStop stops[3];
};

/// @brief Most layers in a recipe.
constexpr uint32_t max_particle_layers3d = 2;
/// @brief Most particles one effect can have alive at once.
constexpr uint32_t max_particles3d = 1024;

/// @brief A complete particle effect, for example flames plus embers.
struct ParticleRecipe3D {
  /// @brief The kinds of particles, born in this order.
  ParticleLayer3D layers[max_particle_layers3d];
  /// @brief Entries of `layers` in use, at least 1.
  uint32_t layer_count = 1;
  /// @brief Keep going until stopped.
  bool loop = true;
  /// @brief Without `loop`, how long particles are born for, in milliseconds.
  uint32_t duration_ms = 500;
};

/// @brief A finished picture and the depth it was drawn with.
struct ParticlePicture3D {
  /// @brief First pixel, RGB565 with red in the low bits like every SDK surface.
  uint16_t *pixels = nullptr;
  /// @brief Pixels from one row to the next.
  size_t stride = 0;
  /// @brief First value of Renderer3D::depth_capture(), or of a copy that has `depth_offset` added.
  const uint16_t *depth = nullptr;
  /// @brief Values from one row of depth to the next.
  size_t depth_stride = 0;
  /// @brief What was added to every depth value, 0 or 1.
  uint16_t depth_offset = 0;
  /// @brief Width in pixels, at most 1024.
  int width = 0;
  /// @brief Height in pixels.
  int height = 0;
  /// @brief Width of the part in the middle that the player sees.
  int shown_width = 0;
  /// @brief Height of the part in the middle that the player sees.
  int shown_height = 0;
  /// @brief The fog the picture was drawn with; particles fade into it.
  Fog3DValue fog{};
};

BLIT3D_VARIANT_BEGIN
/// @brief Turn settings into a recipe, which you can change further before preparing it.
/// @param settings A preset and its adjustments. Values out of range are clamped.
/// @return The recipe.
ParticleRecipe3D particle_recipe3d(const ParticleSettings3D &settings) noexcept;

/// @brief Check that a recipe's values are finite and in range.
/// @param recipe The recipe.
/// @return true when it can be played.
bool valid_particle_recipe3d(const ParticleRecipe3D &recipe) noexcept;

/// @brief Most particles a recipe can have alive at once. An effect that plays once counts two bursts, so
/// a second one can start while the first still fades.
/// @param recipe The recipe.
/// @return The number, from 1 to max_particles3d.
uint32_t particle_capacity3d(const ParticleRecipe3D &recipe) noexcept;

/// @brief One playing particle effect with its own pool, clock and random numbers.
///
/// prepare() reserves the pool. Nothing after it allocates. The same seed, poses and update times always
/// give the same particles.
class ParticleEffect3D {
public:
  /// @brief Reserve the pool and choose what to play. Removes live particles and stops.
  /// @param recipe The effect.
  /// @param capacity Most live particles, up to max_particles3d; 0 reserves particle_capacity3d().
  /// @return false, changing nothing, when the recipe or capacity is out of range.
  bool prepare(const ParticleRecipe3D &recipe, uint32_t capacity = 0);
  /// @brief Change the effect while it plays, without allocating. Live particles take the new look. A
  /// recipe that needs more particles than the pool holds loses some; see dropped().
  /// @param recipe The effect.
  /// @return false, changing nothing, before prepare() or when the recipe is out of range.
  bool set_recipe(const ParticleRecipe3D &recipe) noexcept;
  /// @brief Start over at a place: clears the pool and plays from the beginning.
  /// @param now Current time in milliseconds; later update() times are measured from it.
  /// @param pose Where particles are born and which way is up for them. Its scale is ignored.
  /// @param seed Random seed; 0 picks a fixed nonzero one.
  /// @param warm_ms Play this much of the effect at once, so a fire does not start from nothing.
  void start(uint32_t now, const Affine3D &pose, uint32_t seed = 1, uint32_t warm_ms = 0) noexcept;
  /// @brief Move the emitter. Particles that are already flying stay where they are in the world.
  /// @param pose The new pose.
  void set_pose(const Affine3D &pose) noexcept { pose_ = pose; }
  /// @brief Play the effect once now. A looping effect adds its burst and carries on; one that plays once
  /// starts again and keeps the particles still flying. Needs start() first.
  void burst() noexcept;
  /// @brief Advance to `now`: new particles are born and old ones vanish.
  /// @param now Current time in milliseconds, on the clock passed to start().
  void update(uint32_t now) noexcept;
  /// @brief Stop new births.
  /// @param clear true to remove flying particles too.
  void stop(bool clear = false) noexcept;
  /// @brief Test whether particles are still being born.
  /// @return true until a single play ends or stop() is called.
  bool emitting() const noexcept { return emitting_; }
  /// @brief Test whether there is anything left to draw or to be born.
  /// @return true while emitting or while a particle is alive.
  bool playing() const noexcept { return emitting_ || count_; }
  /// @brief Live particles.
  /// @return The count.
  size_t active_count() const noexcept { return count_; }
  /// @brief Most particles that fit.
  /// @return The size reserved by prepare().
  size_t capacity() const noexcept { return pool_.size(); }
  /// @brief Particles that were not born because the pool was full.
  /// @return The count since start().
  uint32_t dropped() const noexcept { return dropped_; }
  /// @brief Work out every live particle at the time of the last update(), oldest first.
  /// @param output Receives the particles, for Renderer3D::set_particles().
  /// @param capacity Entries `output` holds.
  /// @return How many were written.
  size_t write(Particle3DValue *output, size_t capacity) const noexcept;

private:
  struct State {
    Vec3D origin, velocity;
    float size = 0;
    blit::particle_core::Life life;
    uint8_t layer = 0, variant = 0;
  };
  struct LayerClock {
    blit::particle_core::Random random;
    blit::particle_core::Births births;
    // Emitter time the births schedule started, and when the burst repeats.
    uint64_t start_us = 0, next_burst_us = UINT64_MAX;
  };
  void begin(uint64_t at_us) noexcept;
  void advance(uint64_t delta_us) noexcept;
  void expire(uint64_t at_us) noexcept;
  void spawn(uint32_t layer, uint64_t born_us) noexcept;
  void spawn_burst(uint32_t layer, uint64_t born_us) noexcept;
  ParticleRecipe3D recipe_;
  std::vector<State> pool_;
  LayerClock clocks_[max_particle_layers3d];
  Affine3D pose_{};
  size_t count_ = 0;
  uint64_t elapsed_us_ = 0, end_us_ = 0, next_expiry_us_ = UINT64_MAX;
  uint32_t previous_ = 0, dropped_ = 0;
  bool started_ = false, emitting_ = false;
};

/// @brief Draws particles over a picture that is already finished. Reprojection3D uses it to keep
/// particles out of the picture it warps. Renderer3D::set_particles() is faster where it works, and sorts
/// particles together with alpha billboards.
class ParticlePainter3D {
public:
  ParticlePainter3D();
  ~ParticlePainter3D();
  ParticlePainter3D(const ParticlePainter3D &) = delete;
  ParticlePainter3D &operator=(const ParticlePainter3D &) = delete;
  /// @brief Reserve what draw() needs, as Renderer3D::prepare_particles() does.
  /// @param limits How many particles and pixels one picture may have.
  /// @return false for too many particles or when memory runs out.
  bool prepare(const ParticleLimits3D &limits);
  /// @brief Draw particles, hidden by what the picture's depth shows in front of them. Never allocates.
  /// @param picture The picture and its depth.
  /// @param camera The camera of the whole picture.
  /// @param particles The particles.
  /// @param count How many; those beyond the reserved number are left out.
  void draw(const ParticlePicture3D &picture, const Camera3DValue &camera, const Particle3DValue *particles, size_t count) noexcept;

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
BLIT3D_VARIANT_END

}
