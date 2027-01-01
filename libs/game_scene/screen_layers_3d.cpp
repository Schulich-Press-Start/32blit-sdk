#include "screen_layers_3d.hpp"
#include "../three_d/detail/lens_flare.hpp"
#include "../three_d/detail/sky.hpp"
#include "graphics/surface.hpp"

namespace sdk::detail {
BLIT3D_VARIANT_BEGIN
namespace {
  // The sun on the centre of the rendered frame that is `width` x `height` pixels large.
  bool sun_on(const Sky3DValue &sky, const Camera3DValue &camera, int width, int height, effects::ShownSun &sun) noexcept {
    const int frame_width = Renderer3D::render_width(), frame_height = Renderer3D::render_height();
    effects::View view;
    if(!view.set(camera, frame_width, frame_height)) return false;
    sun = effects::shown_sun(view, sky.sun, effects::sun_radius(view), (frame_width - width) / 2, (frame_height - height) / 2);
    return true;
  }
}

float warped_sun_visibility3d(const Sky3DValue &sky, const Camera3DValue &camera, const uint16_t *keys) noexcept {
  const int width = Renderer3D::screen_width() / Renderer3D::output_scale(), height = Renderer3D::screen_height() / Renderer3D::output_scale();
  effects::ShownSun sun;
  if(!has_lens_flare3d(sky) || !sun_on(sky, camera, width, height, sun) || !sun.on_screen()) return 0;
  if(!keys) return 1;
  constexpr uint16_t background_key = 1;
  return float(effects::free_sun_points(keys, size_t(width), 0, height, sun, background_key)) / float(effects::flare_points);
}

void draw_lens_flare3d(blit::Surface &picture, const ScreenLayers3D &layers) noexcept {
  const auto &sky = layers.sky;
  effects::ShownSun sun;
  const int width = picture.bounds.w, height = picture.bounds.h;
  if(!(layers.sun_visible > 0) || !has_lens_flare3d(sky) || !sun_on(sky, layers.camera, width, height, sun)) return;
  const effects::PreparedFlare flare = effects::prepare_flare(sun.sun, width, height, sky.sun_color,
    sky.lens_flare * sky.sun_strength * layers.sun_visible, effects::RedBits::Low);
  effects::Band band;
  band.pixels = reinterpret_cast<uint16_t *>(picture.data);
  band.pixel_stride = picture.row_stride / 2;
  band.width = width;
  band.rows = height;
  effects::draw_flare(band, flare);
}
BLIT3D_VARIANT_END
}
