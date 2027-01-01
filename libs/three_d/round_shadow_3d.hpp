#pragma once

#include "three_d.hpp"

// Where the round shadow of an object belongs: on the surface below it, tilted with that surface and
// fainter the higher the object is. This knows nothing about scenes or physics. A game answers "what
// is below this point" from whatever it has, and hands the result to Renderer3D::set_round_shadows().
// The RoundShadow3D component of a scene runs on the same function.

namespace sdk {
  /// @brief How an object's round shadow looks.
  struct RoundShadowStyle3D {
    /// @brief Distance from the centre to where the shadow has faded out, in world units.
    float radius = .5f;
    /// @brief Darkness in the middle while the object stands on the ground, 0 to 1.
    float opacity = .5f;
    /// @brief Height above the ground at which the shadow is gone, in world units. Below it the shadow
    /// fades evenly.
    float max_height = 4;
    /// @brief Shadow colour.
    Color3D color{0, 0, 0};
  };
  /// @brief The surface below an object.
  struct RoundShadowGround3D {
    /// @brief Where a line straight down meets it, in world space.
    Vec3D point{};
    /// @brief The direction it faces; need not be normalised.
    Vec3D normal{0, 1, 0};
  };

  /// @brief Place a round shadow on the ground below an object. It asks for the ground once.
  /// There is no shadow when nothing lies within `max_height` below the object, so an object over a deep
  /// gap has none, and one that steps off a ledge drops its shadow to the floor below.
  /// @param feet The lowest point of the object, in world space.
  /// @param style Size, darkness and reach.
  /// @param cast Called as `cast(Vec3D origin, float distance, RoundShadowGround3D &ground)`. It looks
  /// straight down from origin, fills in the nearest surface and returns false when there is none within
  /// distance. The origin is one radius above the feet, so feet that sink into the ground still find it.
  /// Leave the object itself out.
  /// @param shadow Receives the shadow; unchanged when there is none.
  /// @return false when there is no shadow to draw.
  template<class Cast>
  bool find_round_shadow3d(const Vec3D &feet, const RoundShadowStyle3D &style, Cast &&cast, RoundShadow3DValue &shadow) {
    if(!(style.radius > 0 && style.opacity > 0 && style.max_height > 0)) return false;
    RoundShadowGround3D ground;
    if(!cast(Vec3D{feet.x, feet.y + style.radius, feet.z}, style.radius + style.max_height, ground)) return false;
    const float above = feet.y - ground.point.y, height = above > 0 ? above : 0;
    // A wall met on its way down has no top to lie on.
    if(!(height < style.max_height) || !(ground.normal.y > 0)) return false;
    shadow.position = ground.point;
    shadow.normal = ground.normal;
    shadow.radius = style.radius;
    shadow.opacity = style.opacity * (1 - height / style.max_height);
    shadow.color = style.color;
    return true;
  }
}
