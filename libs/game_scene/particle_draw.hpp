#pragma once

#include "vfx_descriptor.hpp"
#include "graphics/surface.hpp"
#include <cmath>

namespace sdk::detail {
  /// Renderer-independent prepared draw stream, also used by SDL/browser previews.
  /// Particle positions are sprite centres; clip clocks are each particle's own age.
  template<class Draw>
  inline void for_each_vfx_particle(const VfxLayer &layer, const blit::ParticleEmitter &emitter,
                                   const VfxAnimation *clip, Draw draw) {
    for(size_t i = 0; i < emitter.active_count(); ++i) {
      const auto &p = emitter.particles()[i];
      if(p.size <= 0 || p.color.a == 0) continue;
      const unsigned cell = clip ? clip->cell_at(static_cast<unsigned>(p.age_ms) + layer.clip_offset_ms) : layer.cell;
      draw(p, cell);
    }
  }

  /// Straight-alpha nearest-neighbour sprite draw with arbitrary 2D rotation, scale and tint.
  /// Use draw_particle_sprite(), which picks the cheaper blit when nothing is transformed.
  inline void draw_particle_sprite_transformed(blit::Surface &target, blit::Surface &source, const blit::Rect &frame,
                                               const blit::Particle &particle, blit::Vec2 view_origin = blit::Vec2()) {
    if(particle.size <= 0 || !particle.color.a || target.clip.w <= 0 || target.clip.h <= 0) return;
    const float cx = particle.pos.x - view_origin.x, cy = particle.pos.y - view_origin.y;
    const auto &tint = particle.color;
    const float cosine = std::cos(particle.rotation), sine = std::sin(particle.rotation);
    const float hw = frame.w * particle.size * .5f, hh = frame.h * particle.size * .5f;
    const float bx = std::abs(cosine) * hw + std::abs(sine) * hh;
    const float by = std::abs(sine) * hw + std::abs(cosine) * hh;
    const float left = std::max({std::floor(cx - bx), float(target.clip.x), 0.0f});
    const float top = std::max({std::floor(cy - by), float(target.clip.y), 0.0f});
    const float right = std::min({std::ceil(cx + bx), float(target.clip.x + target.clip.w), float(target.bounds.w)});
    const float bottom = std::min({std::ceil(cy + by), float(target.clip.y + target.clip.h), float(target.bounds.h)});
    if(!(left < right && top < bottom)) return;
    const auto saved_pen = target.pen;
    const float inverse = 1.0f / particle.size;
    const auto multiply = [](uint8_t a, uint8_t b) { return uint8_t((unsigned(a) * b + 127) / 255); };
    for(int y = int(top); y < int(bottom); ++y) {
      for(int x = int(left); x < int(right); ++x) {
        const float dx = x + .5f - cx, dy = y + .5f - cy;
        const float u = (cosine * dx + sine * dy) * inverse + frame.w * .5f;
        const float v = (-sine * dx + cosine * dy) * inverse + frame.h * .5f;
        if(u < 0 || v < 0 || u >= frame.w || v >= frame.h) continue;
        auto texel = source.get_pixel(blit::Point(frame.x + int(u), frame.y + int(v)));
        texel.r = multiply(texel.r, tint.r); texel.g = multiply(texel.g, tint.g);
        texel.b = multiply(texel.b, tint.b); texel.a = multiply(texel.a, tint.a);
        if(!texel.a) continue;
        target.pen = texel;
        target.pixel({x, y});
      }
    }
    target.pen = saved_pen;
  }

  /// Draw one particle's sprite centred on its position. This deliberately remains a 2D surface consumer,
  /// not a parallel 3D/Pip renderer. Unrotated, unscaled, untinted particles are a plain Surface::blit with
  /// the same pixels as draw_particle_sprite_transformed().
  inline void draw_particle_sprite(blit::Surface &target, blit::Surface &source, const blit::Rect &frame,
                                   const blit::Particle &particle, blit::Vec2 view_origin = blit::Vec2()) {
    const auto &tint = particle.color;
    if(particle.rotation != 0 || particle.size != 1 || tint.r != 255 || tint.g != 255 || tint.b != 255 || tint.a != 255) {
      draw_particle_sprite_transformed(target, source, frame, particle, view_origin);
      return;
    }
    // The transformed path samples texel floor(x + 0.5 - cx + w / 2) at pixel x, so texel 0 lands at this edge.
    const float left = std::ceil(particle.pos.x - view_origin.x - frame.w * .5f - .5f);
    const float top = std::ceil(particle.pos.y - view_origin.y - frame.h * .5f - .5f);
    // Both paths stop at the surface edge as well as the clip.
    const blit::Rect visible = target.clip.intersection({0, 0, target.bounds.w, target.bounds.h});
    if(!(left < float(visible.x + visible.w) && left + frame.w > float(visible.x) &&
         top < float(visible.y + visible.h) && top + frame.h > float(visible.y))) return;
    const auto saved_clip = target.clip;
    target.clip = visible;
    target.blit(&source, frame, blit::Point(int(left), int(top)));
    target.clip = saved_clip;
  }
}
