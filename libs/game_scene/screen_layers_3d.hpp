#pragma once
// Private to BlitScene3D: what the presenter draws over a finished 3D picture, before it is enlarged
// and before the game draws its HUD.

#include "three_d.hpp"
#include "three_d_components.hpp"
#include "environment_3d.hpp"

namespace blit { struct Surface; }

namespace sdk::detail {
BLIT3D_VARIANT_BEGIN
  /// @brief Everything that still has to be drawn over one finished picture. It travels with that
  /// picture, so a frame shown later never gets the camera, sun or effects of the frame after it.
  struct ScreenLayers3D {
    /// @brief Screen effects, applied first.
    PostFx3D fx{};
    /// @brief The camera of the whole rendered frame, guard band included.
    Camera3DValue camera{};
    /// @brief The sky the picture was drawn with; its lens_flare is the author's strength.
    Sky3DValue sky{};
    /// @brief Share of the sun the picture leaves free, from 0 to 1.
    float sun_visible = 0;
    /// @brief Rain or snow that is not in the picture yet.
    Weather3DValue weather{};
    /// @brief The fog the picture was drawn with. Particles that are not in the picture yet fade into it.
    Fog3DValue fog{};
    /// @brief The rows of the picture, guard band included, where something held in front of the camera can show.
    int held_first = 0, held_end = 0;
  };

  /// @brief Whether a picture of this sky can have a lens flare at all.
  inline bool has_lens_flare3d(const Sky3DValue &sky) noexcept { return sky.enabled && sky.lens_flare > 0 && sky.sun_strength > 0; }

  /// @brief Share of the sun that a warped picture leaves free.
  /// @param sky The sky the picture was drawn with.
  /// @param camera The camera of the whole rendered frame that matches the picture.
  /// @param keys The warp's keys, one per pixel: depth + 1, or 0 for a hole. Null asks whether any part of
  /// the sun is on the screen, so the keys are worth making.
  /// @return From 0 to 1.
  float warped_sun_visibility3d(const Sky3DValue &sky, const Camera3DValue &camera, const uint16_t *keys) noexcept;

  /// @brief Add the glare of the sun to a finished picture.
  /// @param picture The shown picture or the whole rendered frame, RGB565.
  /// @param layers What belongs to this picture.
  /// @param lanes The renderer when its second core is free to draw half of the rows, or null. The
  /// result is the same either way.
  void draw_lens_flare3d(blit::Surface &picture, const ScreenLayers3D &layers, Renderer3D *lanes = nullptr) noexcept;
BLIT3D_VARIANT_END
}
