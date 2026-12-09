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

  /// Straight-alpha nearest-neighbour sprite draw with arbitrary 2D rotation/tint.
  /// This deliberately remains a 2D surface consumer, not a parallel 3D/Pip renderer.
  inline void draw_particle_sprite(blit::Surface &target, blit::Surface &source, const blit::Rect &frame,
                                   const blit::Particle &particle, blit::Vec2 view_origin = blit::Vec2()) {
    if(particle.size <= 0 || !particle.color.a || target.clip.w <= 0 || target.clip.h <= 0) return;
    const double cx = double(particle.pos.x) - view_origin.x, cy = double(particle.pos.y) - view_origin.y;
    const double cosine = std::cos(particle.rotation), sine = std::sin(particle.rotation);
    const double hw = frame.w * double(particle.size) * .5, hh = frame.h * double(particle.size) * .5;
    const double bx = std::abs(cosine) * hw + std::abs(sine) * hh;
    const double by = std::abs(sine) * hw + std::abs(cosine) * hh;
    const double left = std::max({std::floor(cx - bx), double(target.clip.x), 0.0});
    const double top = std::max({std::floor(cy - by), double(target.clip.y), 0.0});
    const double right = std::min({std::ceil(cx + bx), double(target.clip.x) + target.clip.w, double(target.bounds.w)});
    const double bottom = std::min({std::ceil(cy + by), double(target.clip.y) + target.clip.h, double(target.bounds.h)});
    if(left >= right || top >= bottom) return;
    const auto saved_pen = target.pen;
    const double inverse = 1.0 / particle.size;
    const auto multiply = [](uint8_t a, uint8_t b) { return uint8_t((unsigned(a) * b + 127) / 255); };
    for(int y = int(top); y < int(bottom); ++y) {
      for(int x = int(left); x < int(right); ++x) {
        const double dx = x + .5 - cx, dy = y + .5 - cy;
        const double u = (cosine * dx + sine * dy) * inverse + frame.w * .5;
        const double v = (-sine * dx + cosine * dy) * inverse + frame.h * .5;
        if(u < 0 || v < 0 || u >= frame.w || v >= frame.h) continue;
        auto texel = source.get_pixel(blit::Point(frame.x + int(u), frame.y + int(v)));
        texel.r = multiply(texel.r, particle.color.r); texel.g = multiply(texel.g, particle.color.g);
        texel.b = multiply(texel.b, particle.color.b); texel.a = multiply(texel.a, particle.color.a);
        if(!texel.a) continue;
        target.pen = texel;
        target.pixel({x, y});
      }
    }
    target.pen = saved_pen;
  }
}
