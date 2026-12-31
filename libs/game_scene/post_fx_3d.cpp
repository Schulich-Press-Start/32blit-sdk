#include "post_fx_3d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <cmath>

namespace sdk::detail {
BLIT3D_VARIANT_BEGIN
  namespace {
    constexpr int downsample = 4;
    int reduced(int size) noexcept { return (size + downsample - 1) / downsample; }
    void axis_vignette(uint16_t *factors, int n) noexcept {
      const int64_t extent = int64_t(n) * n;
      for(int i = 0; i < n; ++i) {
        const int64_t d = 2 * i + 1 - n;
        factors[i] = uint16_t(d * d * 256 / extent);
      }
    }
  }

  void PostFx3DPass::prepare(int width, int height) {
    max_width_ = width; max_height_ = height;
    const size_t count = size_t(reduced(width)) * reduced(height);
    bright_.resize(count); blur_.resize(count);
    vignette_x_.resize(width); vignette_y_.resize(height);
  }

  bool PostFx3DPass::apply(blit::Surface &surface, const PostFx3D &fx) noexcept {
    if(!fx.enabled) return true;
    const bool bloom = fx.bloom_enabled && fx.bloom_intensity > 0 && fx.bloom_threshold < 1;
    if(!bloom && !fx.vignette && fx.exposure == 1 && fx.tint_r == 255 && fx.tint_g == 255 && fx.tint_b == 255) return true;
    const int w = surface.bounds.w, h = surface.bounds.h;
    if(w <= 0 || h <= 0 || w > max_width_ || h > max_height_ || !surface.data ||
       surface.format != blit::PixelFormat::RGB565 || surface.pixel_stride != 2 ||
       surface.row_stride < size_t(w) * 2 || (surface.row_stride & 1) || (uintptr_t(surface.data) & 1)) return false;
    const auto row = [&](int y) { return reinterpret_cast<uint16_t *>(surface.data + size_t(y) * surface.row_stride); };
    const int bw = reduced(w), bh = reduced(h);
    const unsigned bloom_q8 = unsigned(std::lround(fx.bloom_intensity * 256));
    const unsigned vignette_q8 = unsigned(std::lround(fx.vignette * 256));
    if(vignette_q8 && w != vignette_width_) {
      axis_vignette(vignette_x_.data(),w); vignette_width_ = w;
    }
    if(vignette_q8 && h != vignette_height_) {
      axis_vignette(vignette_y_.data(),h); vignette_height_ = h;
    }
    if(bloom) {
      const unsigned threshold = unsigned(std::lround(fx.bloom_threshold * 255));
      // Precompute equivalent 5-bit and 6-bit channel thresholds so the pixel loop skips 8-bit expansion.
      unsigned tr5 = 0;
      while(tr5 < 32 && (((tr5 << 3) | (tr5 >> 2)) <= threshold)) ++tr5;
      unsigned tg6 = 0;
      while(tg6 < 64 && (((tg6 << 2) | (tg6 >> 4)) <= threshold)) ++tg6;
      const int full_bx = w / downsample;
      for(int by = 0; by < bh; ++by) {
        const int y0 = by * downsample, y1 = std::min(y0 + downsample, h);
        auto *dst = bright_.data() + size_t(by) * bw;
        if(y1 - y0 == downsample) {
          const uint16_t *r0 = row(y0), *r1 = row(y0 + 1), *r2 = row(y0 + 2), *r3 = row(y0 + 3);
          const auto accum4 = [&](const uint16_t *p, unsigned &rr, unsigned &gg, unsigned &bb) {
            for(int i = 0; i < 4; ++i) {
              const unsigned v = p[i];
              const unsigned r = v & 31, g = (v >> 5) & 63, b = v >> 11;
              if(r >= tr5 || g >= tg6 || b >= tr5) { rr += r; gg += g; bb += b; }
            }
          };
          for(int bx = 0; bx < full_bx; ++bx) {
            const int x0 = bx * downsample;
            unsigned rr = 0, gg = 0, bb = 0;
            accum4(r0 + x0, rr, gg, bb);
            accum4(r1 + x0, rr, gg, bb);
            accum4(r2 + x0, rr, gg, bb);
            accum4(r3 + x0, rr, gg, bb);
            dst[bx] = {uint8_t((rr + 8) >> 4), uint8_t((gg + 8) >> 4), uint8_t((bb + 8) >> 4)};
          }
          for(int bx = full_bx; bx < bw; ++bx) {
            const int x0 = bx * downsample, x1 = std::min(x0 + downsample, w);
            unsigned rr = 0, gg = 0, bb = 0;
            for(int y = y0; y < y1; ++y) {
              const auto *pixels = row(y);
              for(int x = x0; x < x1; ++x) {
                const unsigned v = pixels[x];
                const unsigned r = v & 31, g = (v >> 5) & 63, b = v >> 11;
                if(r >= tr5 || g >= tg6 || b >= tr5) { rr += r; gg += g; bb += b; }
              }
            }
            const unsigned n = unsigned((x1 - x0) * downsample);
            dst[bx] = {uint8_t((rr + n/2) / n), uint8_t((gg + n/2) / n), uint8_t((bb + n/2) / n)};
          }
        } else {
          for(int bx = 0; bx < bw; ++bx) {
            const int x0 = bx * downsample, x1 = std::min(x0 + downsample, w);
            unsigned rr = 0, gg = 0, bb = 0;
            for(int y = y0; y < y1; ++y) {
              const auto *pixels = row(y);
              for(int x = x0; x < x1; ++x) {
                const unsigned v = pixels[x];
                const unsigned r = v & 31, g = (v >> 5) & 63, b = v >> 11;
                if(r >= tr5 || g >= tg6 || b >= tr5) { rr += r; gg += g; bb += b; }
              }
            }
            const unsigned n = unsigned((x1 - x0) * (y1 - y0));
            dst[bx] = {uint8_t((rr + n/2) / n), uint8_t((gg + n/2) / n), uint8_t((bb + n/2) / n)};
          }
        }
      }
      const auto tent = [](Light a, Light c, Light b) -> Light {
        return {uint8_t((a.r + c.r*2 + b.r + 2) >> 2), uint8_t((a.g + c.g*2 + b.g + 2) >> 2),
                uint8_t((a.b + c.b*2 + b.b + 2) >> 2)};
      };
      for(int y = 0; y < bh; ++y) {
        const auto *src = bright_.data() + size_t(y) * bw;
        auto *dst = blur_.data() + size_t(y) * bw;
        if(bw == 1) {
          dst[0] = src[0];
        } else {
          dst[0] = tent(src[0], src[0], src[1]);
          for(int x = 1; x < bw - 1; ++x) dst[x] = tent(src[x - 1], src[x], src[x + 1]);
          dst[bw - 1] = tent(src[bw - 2], src[bw - 1], src[bw - 1]);
        }
      }
      for(int y = 0; y < bh; ++y) {
        const auto *above = blur_.data() + size_t(y > 0 ? y - 1 : 0) * bw;
        const auto *mid = blur_.data() + size_t(y) * bw;
        const auto *below = blur_.data() + size_t(y + 1 < bh ? y + 1 : bh - 1) * bw;
        auto *dst = bright_.data() + size_t(y) * bw;
        for(int x = 0; x < bw; ++x) dst[x] = tent(above[x], mid[x], below[x]);
      }
    }
    uint16_t red[32], green[64], blue[32];
    const auto grade = [&](auto &table, unsigned tint) {
      const unsigned gain = unsigned(std::lround(fx.exposure * tint * (256.f / 255.f)));
      for(unsigned i = 0; i < sizeof(table)/sizeof(table[0]); ++i) table[i] = uint16_t((i*gain+128)>>8);
    };
    grade(red, fx.tint_r); grade(green, fx.tint_g); grade(blue, fx.tint_b);
    if(!vignette_q8) {
      uint16_t red_p[32], green_p[64], blue_p[32];
      for(unsigned i = 0; i < 32; ++i) red_p[i] = std::min<uint16_t>(red[i], 31);
      for(unsigned i = 0; i < 64; ++i) green_p[i] = uint16_t(std::min<uint16_t>(green[i], 63) << 5);
      for(unsigned i = 0; i < 32; ++i) blue_p[i] = uint16_t(std::min<uint16_t>(blue[i], 31) << 11);
      if(!bloom) {
        for(int y = 0; y < h; ++y) {
          auto *pixels = row(y);
          for(int x = 0; x < w; ++x) {
            const unsigned p = pixels[x];
            pixels[x] = uint16_t(red_p[p & 31] | green_p[(p >> 5) & 63] | blue_p[p >> 11]);
          }
        }
        return true;
      }
      for(int y = 0; y < h; ++y) {
        auto *pixels = row(y);
        const auto *glow = bright_.data() + size_t(y / downsample) * bw;
        for(int bx = 0; bx < bw; ++bx) {
          const int x0 = bx * downsample, x1 = std::min(x0 + downsample, w);
          const auto light = glow[bx];
          const unsigned gr = (light.r * bloom_q8 + 128) >> 8;
          const unsigned gg = (light.g * bloom_q8 + 128) >> 8;
          const unsigned gb = (light.b * bloom_q8 + 128) >> 8;
          if((gr | gg | gb) == 0) {
            for(int x = x0; x < x1; ++x) {
              const unsigned p = pixels[x];
              pixels[x] = uint16_t(red_p[p & 31] | green_p[(p >> 5) & 63] | blue_p[p >> 11]);
            }
          } else {
            for(int x = x0; x < x1; ++x) {
              const unsigned p = pixels[x];
              const unsigned r = red[p & 31] + gr;
              const unsigned g = green[(p >> 5) & 63] + gg;
              const unsigned b = blue[p >> 11] + gb;
              pixels[x] = uint16_t(std::min(r, 31u) | (std::min(g, 63u) << 5) | (std::min(b, 31u) << 11));
            }
          }
        }
      }
      return true;
    }
    for(int y = 0; y < h; ++y) {
      auto *pixels = row(y);
      const unsigned vy = vignette_y_[y];
      if(!bloom) {
        for(int x = 0; x < w; ++x) {
          const unsigned p = pixels[x];
          const unsigned distance = std::min(256u, unsigned(vignette_x_[x]) + vy);
          const unsigned factor = 256 - ((distance * vignette_q8 + 128) >> 8);
          const unsigned r = (red[p & 31] * factor + 128) >> 8;
          const unsigned g = (green[(p >> 5) & 63] * factor + 128) >> 8;
          const unsigned b = (blue[p >> 11] * factor + 128) >> 8;
          pixels[x] = uint16_t(std::min(r, 31u) | (std::min(g, 63u) << 5) | (std::min(b, 31u) << 11));
        }
      } else {
        const auto *glow = bright_.data() + size_t(y / downsample) * bw;
        for(int bx = 0; bx < bw; ++bx) {
          const int x0 = bx * downsample, x1 = std::min(x0 + downsample, w);
          const auto light = glow[bx];
          const unsigned gr = (light.r * bloom_q8 + 128) >> 8;
          const unsigned gg = (light.g * bloom_q8 + 128) >> 8;
          const unsigned gb = (light.b * bloom_q8 + 128) >> 8;
          for(int x = x0; x < x1; ++x) {
            const unsigned p = pixels[x];
            const unsigned distance = std::min(256u, unsigned(vignette_x_[x]) + vy);
            const unsigned factor = 256 - ((distance * vignette_q8 + 128) >> 8);
            const unsigned r = ((red[p & 31] + gr) * factor + 128) >> 8;
            const unsigned g = ((green[(p >> 5) & 63] + gg) * factor + 128) >> 8;
            const unsigned b = ((blue[p >> 11] + gb) * factor + 128) >> 8;
            pixels[x] = uint16_t(std::min(r, 31u) | (std::min(g, 63u) << 5) | (std::min(b, 31u) << 11));
          }
        }
      }
    }
    return true;
  }
BLIT3D_VARIANT_END
}
