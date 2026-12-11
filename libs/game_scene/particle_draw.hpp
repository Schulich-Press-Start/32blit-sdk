#pragma once

#include "vfx_descriptor.hpp"
#include "graphics/surface.hpp"
#include <cmath>

namespace sdk::detail {
  /// Renderer-independent prepared draw stream, also used by SDL/browser previews.
  /// Particle positions are sprite centres; clip clocks are each particle's own age.
  /// A layer streak first yields the trailing copies, farthest first, then the particle itself.
  template<class Draw>
  inline void for_each_vfx_particle(const VfxLayer &layer, const blit::ParticleEmitter &emitter,
                                   const VfxAnimation *clip, Draw draw) {
    for(size_t i = 0; i < emitter.active_count(); ++i) {
      const auto &p = emitter.particles()[i];
      if(p.size <= 0 || p.color.a == 0) continue;
      const unsigned cell = clip ? clip->cell_at(static_cast<unsigned>(p.age_ms) + layer.clip_offset_ms) : layer.cell;
      if(layer.streak.ms) {
        const float speed = std::sqrt(p.vel.x * p.vel.x + p.vel.y * p.vel.y);
        const float length = std::min(speed * float(layer.streak.ms) / 1000.0f, float(layer.streak.max_length));
        if(length >= 1) {
          blit::Particle copy = p;
          const blit::Vec2 back(p.vel.x / speed, p.vel.y / speed);
          const float fade = (255 - float(layer.streak.tail_alpha)) / 255.0f / length;
          for(int step = int(length); step >= 1; --step) {
            copy.pos = p.pos - back * float(step);
            copy.color.a = uint8_t(float(p.color.a) * (1 - fade * float(step)) + 0.5f);
            if(copy.color.a) draw(static_cast<const blit::Particle &>(copy), cell);
          }
        }
      }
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
    // Neighbouring pixels usually sample the same texel colour (scaled sprites, flat discs): each colour is
    // tinted once, and a run of equal colours is blended as one span, giving the same pixels as pixel() each.
    blit::Pen raw, texel, run;
    int sampled_u = -1, sampled_v = -1, run_start = 0, run_length = 0;
    const auto flush = [&](int y) {
      if(!run_length) return;
      target.pen = run;
      target.h_span({run_start, y}, int16_t(run_length));
      run_length = 0;
    };
    const auto plot = [&](int x, int y, float u, float v) {
      if(u < 0 || v < 0 || u >= frame.w || v >= frame.h) { flush(y); return; }
      if(int(u) != sampled_u || int(v) != sampled_v) {
        sampled_u = int(u); sampled_v = int(v);
        const auto sample = source.get_pixel(blit::Point(frame.x + sampled_u, frame.y + sampled_v));
        if(sample.r != raw.r || sample.g != raw.g || sample.b != raw.b || sample.a != raw.a || !raw.a) {
          raw = sample;
          texel = {multiply(raw.r, tint.r), multiply(raw.g, tint.g), multiply(raw.b, tint.b), multiply(raw.a, tint.a)};
        }
      }
      if(!texel.a) { flush(y); return; }
      if(run_length && texel.r == run.r && texel.g == run.g && texel.b == run.b && texel.a == run.a) { ++run_length; return; }
      flush(y);
      run = texel; run_start = x; run_length = 1;
    };
    if(particle.rotation == 0 && particle.size == 1) {
      // Unscaled: texel 0 sits at the same whole pixel as in draw_particle_sprite()'s blit, and texel
      // coordinates step by one per pixel, so the per-pixel inverse transform is skipped (same pixels).
      const int ox = int(std::ceil(cx - frame.w * .5f - .5f)), oy = int(std::ceil(cy - frame.h * .5f - .5f));
      const int x0 = std::max(int(left), ox), x1 = std::min(int(right), ox + frame.w);
      for(int y = std::max(int(top), oy); y < std::min(int(bottom), oy + frame.h); ++y) {
        for(int x = x0; x < x1; ++x) plot(x, y, float(x - ox), float(y - oy));
        flush(y);
      }
    } else {
      for(int y = int(top); y < int(bottom); ++y) {
        for(int x = int(left); x < int(right); ++x) {
          const float dx = x + .5f - cx, dy = y + .5f - cy;
          plot(x, y, (cosine * dx + sine * dy) * inverse + frame.w * .5f, (-sine * dx + cosine * dy) * inverse + frame.h * .5f);
        }
        flush(y);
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

  /// Draw one particle of a disc layer (VfxLayer::disc_count > 0) with flat-colour spans, like the Surface::circle
  /// and Surface::pixel calls of hand-written 32blit effects: per disc a filled circle of radius int(size * scale)
  /// pixels (the same pixels as Surface::circle), or the single pixel containing the particle for radius 0, in the
  /// particle's straight-alpha colour. Unlike Surface::circle it stays inside the target clip. Restores the target pen.
  /// `zoom` magnifies for editor views: positions and radii scale by it and a pixel becomes a zoom-sized square;
  /// runtime drawing uses 1.
  inline void draw_particle_discs(blit::Surface &target, const VfxLayer &layer, const blit::Particle &particle,
                                  blit::Vec2 view_origin = blit::Vec2(), float zoom = 1) {
    const blit::Rect visible = target.clip.intersection({0, 0, target.bounds.w, target.bounds.h});
    if(particle.size <= 0 || !particle.color.a || visible.w <= 0 || visible.h <= 0) return;
    // Far-off and non-finite particles are rejected before any int conversion; within these limits a truncation
    // corrected downwards is floor() without a library call, which matters for thousands of tiny discs.
    constexpr float limit = 1e9f;
    const auto whole = [](float value) { const int truncated = int(value); return truncated - (float(truncated) > value); };
    if(!(std::abs(particle.pos.x) < 2 * limit && std::abs(particle.pos.y) < 2 * limit)) return;
    // Left/top of the particle's pixel on the target.
    const float left = (float(whole(particle.pos.x)) - view_origin.x) * zoom, top = (float(whole(particle.pos.y)) - view_origin.y) * zoom;
    if(!(std::abs(left) < limit && std::abs(top) < limit)) return;
    const int pixel_x = whole(left), pixel_y = whole(top);
    const int extent = zoom == 1 ? 1 : int(std::ceil(zoom));
    const auto span = [&](int x, int y, int count) {
      if(y < visible.y || y >= visible.y + visible.h) return;
      const int from = std::max(x, visible.x), to = std::min(x + count, visible.x + visible.w);
      if(from < to) target.h_span({from, y}, int16_t(to - from));
    };
    const auto saved_pen = target.pen;
    for(unsigned i = 0; i < layer.disc_count; ++i) {
      const auto &disc = layer.discs[i];
      const auto alpha = uint8_t((unsigned(particle.color.a) * disc.alpha + 127) / 255);
      if(!alpha) continue;
      // Size and scale are nonnegative and bounded by the recipe limits, so this truncation is floor().
      const int whole_radius = int(std::min(particle.size * disc.scale, limit));
      const int radius = zoom == 1 ? whole_radius : int(std::min(std::round(float(whole_radius) * zoom), limit));
      if(pixel_x + radius + extent <= visible.x || pixel_x - radius >= visible.x + visible.w ||
         pixel_y + radius + extent <= visible.y || pixel_y - radius >= visible.y + visible.h) continue;
      target.pen = blit::Pen(particle.color.r, particle.color.g, particle.color.b, alpha);
      if(!whole_radius) {
        if(zoom == 1) target.pixel({pixel_x, pixel_y});
        else for(int row = pixel_y; row < int(std::ceil(top + zoom)); ++row) span(pixel_x, row, int(std::ceil(left + zoom)) - pixel_x);
        continue;
      }
      const int cx = zoom == 1 ? pixel_x : whole(left + (zoom - 1) * .5f), cy = zoom == 1 ? pixel_y : whole(top + (zoom - 1) * .5f);
      // Surface::circle's midpoint scan; every row is spanned once, so translucent discs blend evenly.
      int x = radius, y = 0, error = -x;
      while(x >= y) {
        const int last = y;
        error += y; ++y; error += y;
        span(cx - x, cy + last, x * 2 + 1);
        if(last) span(cx - x, cy - last, x * 2 + 1);
        if(error >= 0 && x != last) {
          span(cx - last, cy + x, last * 2 + 1);
          if(x) span(cx - last, cy - x, last * 2 + 1);
          error -= x; --x; error -= x;
        }
      }
    }
    target.pen = saved_pen;
  }
}
