#pragma once
#include "three_d.hpp"

/// @file particle_settings_3d.hpp
/// @brief The choices that describe a 3D particle effect. The ParticleEmitter3D component and
/// ParticleEffect3D (particles_3d.hpp) both use them.

namespace sdk {

/// @brief Ready-made particle effects.
enum class ParticlePreset3D : uint32_t {
  /// @brief Flames about a metre high with a few embers.
  Fire = 0,
  /// @brief A slow, grey column that spreads out.
  Smoke = 1,
  /// @brief Short bursts of bright, falling streaks.
  Sparks = 2,
  /// @brief A fast white jet that thins out.
  Steam = 3,
  /// @brief A fireball about three metres wide that turns to smoke, with flying sparks.
  Explosion = 4
};

/// @brief A preset and how it differs from its standard look.
struct ParticleSettings3D {
  /// @brief The effect to start from.
  ParticlePreset3D preset = ParticlePreset3D::Fire;
  /// @brief Keep going until stopped; false plays the effect once.
  bool loop = true;
  /// @brief How many particles, from 0 to 4; 1 is the preset's own amount.
  float amount = 1;
  /// @brief Size of the whole effect, from 0.01 to 100; 2 is twice as large.
  float size = 1;
  /// @brief How fast particles fly, from 0 to 10; 1 is the preset's own speed.
  float speed = 1;
  /// @brief How long each particle lives, from 0.1 to 10; 1 is the preset's own time.
  float life = 1;
  /// @brief How solid the particles are, from 0 to 1.
  float opacity = 1;
  /// @brief Use start_color and end_color instead of the preset's colours.
  bool own_colors = false;
  /// @brief Colour of new particles.
  Color3D start_color{255, 255, 255};
  /// @brief Colour particles turn to before they vanish.
  Color3D end_color{255, 255, 255};
};

/// @brief Check settings for values that cannot be played.
/// @param value The settings.
/// @return nullptr when valid, else a static message naming the problem.
inline const char *validate_particle_settings3d(const ParticleSettings3D &value) noexcept {
  if(value.preset > ParticlePreset3D::Explosion) return "Particle preset must be 0 (Fire), 1 (Smoke), 2 (Sparks), 3 (Steam) or 4 (Explosion).";
  // Written so that NaN fails.
  if(!(value.amount >= 0 && value.amount <= 4)) return "Particle amount must be between 0 and 4.";
  if(!(value.size >= .01f && value.size <= 100)) return "Particle size must be between 0.01 and 100.";
  if(!(value.speed >= 0 && value.speed <= 10)) return "Particle speed must be between 0 and 10.";
  if(!(value.life >= .1f && value.life <= 10)) return "Particle life must be between 0.1 and 10.";
  if(!(value.opacity >= 0 && value.opacity <= 1)) return "Particle opacity must be between 0 and 1.";
  return nullptr;
}

}
