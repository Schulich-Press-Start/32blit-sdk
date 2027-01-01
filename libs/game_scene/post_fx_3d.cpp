#include "post_fx_3d.hpp"
#include "graphics/surface.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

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
    // Rounding values for the vignette, in 256ths, as an ordered pattern. A smooth fade over RGB565's few shades shows
    // as rings when every pixel rounds alike. A whole value stays whole, so pixels outside the vignette keep their colour.
    constexpr uint16_t fade_rounding[8][8] = {
      {2, 130, 34, 162, 10, 138, 42, 170}, {194, 66, 226, 98, 202, 74, 234, 106},
      {50, 178, 18, 146, 58, 186, 26, 154}, {242, 114, 210, 82, 250, 122, 218, 90},
      {14, 142, 46, 174, 6, 134, 38, 166}, {206, 78, 238, 110, 198, 70, 230, 102},
      {62, 190, 30, 158, 54, 182, 22, 150}, {254, 126, 222, 94, 246, 118, 214, 86}};
    // (a + 2c + b + 2) / 4 over `n` bytes.
    void tent_row(const uint8_t *a, const uint8_t *c, const uint8_t *b, uint8_t *dst, int n) noexcept {
      int i = 0;
#if defined(__ARM_NEON)
      for(; i + 8 <= n; i += 8)
        vst1_u8(dst + i, vrshrn_n_u16(vaddq_u16(vaddl_u8(vld1_u8(a + i), vld1_u8(b + i)), vshll_n_u8(vld1_u8(c + i), 1)), 2));
#endif
      for(; i < n; ++i) dst[i] = uint8_t((a[i] + c[i] * 2 + b[i] + 2) >> 2);
    }
#if defined(__ARM_NEON)
    // The bright averages of eight 4x4 blocks, as r, g, b bytes. Same rounding as the scalar loop.
    void bright_blocks(const uint16_t *const rows[4], int x, unsigned tr5, unsigned tg6, uint8_t *dst) noexcept {
      const uint16x8_t five = vdupq_n_u16(31), six = vdupq_n_u16(63), t5 = vdupq_n_u16(uint16_t(tr5)), t6 = vdupq_n_u16(uint16_t(tg6));
      uint16x4_t pair[3][4];
      for(int part = 0; part < 4; ++part) {
        uint16x8_t r = vdupq_n_u16(0), g = r, b = r;
        for(int y = 0; y < 4; ++y) {
          const uint16x8_t v = vld1q_u16(rows[y] + x + part * 8);
          const uint16x8_t vr = vandq_u16(v, five), vg = vandq_u16(vshrq_n_u16(v, 5), six), vb = vshrq_n_u16(v, 11);
          const uint16x8_t lit = vorrq_u16(vorrq_u16(vcgeq_u16(vr, t5), vcgeq_u16(vg, t6)), vcgeq_u16(vb, t5));
          r = vaddq_u16(r, vandq_u16(vr, lit));
          g = vaddq_u16(g, vandq_u16(vg, lit));
          b = vaddq_u16(b, vandq_u16(vb, lit));
        }
        pair[0][part] = vpadd_u16(vget_low_u16(r), vget_high_u16(r));
        pair[1][part] = vpadd_u16(vget_low_u16(g), vget_high_u16(g));
        pair[2][part] = vpadd_u16(vget_low_u16(b), vget_high_u16(b));
      }
      uint8x8x3_t out;
      for(int c = 0; c < 3; ++c)
        out.val[c] = vrshrn_n_u16(vcombine_u16(vpadd_u16(pair[c][0], pair[c][1]), vpadd_u16(pair[c][2], pair[c][3])), 4);
      vst3_u8(dst, out);
    }
#endif
  }

  struct PostFx3DPass::Job {
    PostFx3DPass &pass;
    uint8_t *pixels;
    size_t stride;
    int w, h, bw, bh;
    bool bloom, plain;
    unsigned bloom_q8, vignette_q8, tr5, tg6;
    uint16_t red[32], green[64], blue[32];
    uint16_t *row(int y) const noexcept { return reinterpret_cast<uint16_t *>(pixels + size_t(y) * stride); }
  };

  void PostFx3DPass::prepare(int width, int height) {
    max_width_ = width; max_height_ = height;
    const size_t count = size_t(reduced(width)) * reduced(height);
    bright_.resize(count); blur_.resize(count);
    vignette_x_.resize(width); vignette_y_.resize(height);
    glow_.resize(count ? size_t(reduced(width)) * downsample * 3 * 2 : 0);
  }

  bool PostFx3DPass::apply(blit::Surface &surface, const PostFx3D &fx, Renderer3D *lanes) noexcept {
    if(!fx.enabled) return true;
    const bool bloom = fx.bloom_enabled && fx.bloom_intensity > 0 && fx.bloom_threshold < 1;
    if(!bloom && !fx.vignette && fx.exposure == 1 && fx.tint_r == 255 && fx.tint_g == 255 && fx.tint_b == 255) return true;
    const int w = surface.bounds.w, h = surface.bounds.h;
    if(w <= 0 || h <= 0 || w > max_width_ || h > max_height_ || !surface.data ||
       surface.format != blit::PixelFormat::RGB565 || surface.pixel_stride != 2 ||
       surface.row_stride < size_t(w) * 2 || (surface.row_stride & 1) || (uintptr_t(surface.data) & 1)) return false;
    const int bh = reduced(h);
    const unsigned vignette_q8 = unsigned(std::lround(fx.vignette * 256));
    if(vignette_q8 && w != vignette_width_) {
      axis_vignette(vignette_x_.data(),w); vignette_width_ = w;
    }
    if(vignette_q8 && h != vignette_height_) {
      axis_vignette(vignette_y_.data(),h); vignette_height_ = h;
    }
    Job job{*this, surface.data, size_t(surface.row_stride), w, h, reduced(w), bh, bloom, false,
            unsigned(std::lround(fx.bloom_intensity * 256)), vignette_q8, 0, 0, {}, {}, {}};
    if(bloom) {
      const unsigned threshold = unsigned(std::lround(fx.bloom_threshold * 255));
      // Precompute equivalent 5-bit and 6-bit channel thresholds so the pixel loop skips 8-bit expansion.
      while(job.tr5 < 32 && (((job.tr5 << 3) | (job.tr5 >> 2)) <= threshold)) ++job.tr5;
      while(job.tg6 < 64 && (((job.tg6 << 2) | (job.tg6 >> 4)) <= threshold)) ++job.tg6;
    }
    const auto fill = [&](auto &table, unsigned tint) {
      const unsigned gain = unsigned(std::lround(fx.exposure * tint * (256.f / 255.f)));
      for(unsigned i = 0; i < sizeof(table)/sizeof(table[0]); ++i) table[i] = uint16_t((i*gain+128)>>8);
    };
    fill(job.red, fx.tint_r); fill(job.green, fx.tint_g); fill(job.blue, fx.tint_b);
    // A gain of one leaves colours alone, so pixels without glow need no work at all.
    job.plain = job.red[31] == 31 && job.green[63] == 63 && job.blue[31] == 31;
    if(lanes && bh >= 4) {
      // The downward blur reads one block row across the middle. With both of those rows done first, the
      // halves share nothing that changes and need not wait for each other.
      if(bloom) find_glow(job, bh / 2 - 1, bh / 2 + 1);
      lanes->run_on_lanes(&PostFx3DPass::half, &job);
      return true;
    }
    if(bloom) find_glow(job, 0, bh);
    grade(job, 0, bh, glow_.data());
    return true;
  }

  void PostFx3DPass::half(void *context, int lane) noexcept {
    const auto &job = *static_cast<const Job *>(context);
    auto &pass = job.pass;
    const int middle = job.bh / 2;
    if(job.bloom) pass.find_glow(job, lane ? middle + 1 : 0, lane ? job.bh : middle - 1);
    pass.grade(job, lane ? middle : 0, lane ? job.bh : middle, pass.glow_.data() + (lane ? pass.glow_.size() / 2 : 0));
  }

  void PostFx3DPass::find_glow(const Job &job, int from, int to) noexcept {
    const int w = job.w, h = job.h, bw = job.bw;
    const unsigned tr5 = job.tr5, tg6 = job.tg6;
    const auto row = [&](int y) { return job.row(y); };
    const int full_bx = w / downsample;
    for(int by = from; by < to; ++by) {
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
        int bx = 0;
#if defined(__ARM_NEON)
        const uint16_t *const rows[4] = {r0, r1, r2, r3};
        for(; bx + 8 <= full_bx; bx += 8) bright_blocks(rows, bx * downsample, tr5, tg6, &dst[bx].r);
#endif
        for(; bx < full_bx; ++bx) {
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
    for(int y = from; y < to; ++y) {
      const auto *src = bright_.data() + size_t(y) * bw;
      auto *dst = blur_.data() + size_t(y) * bw;
      if(bw == 1) {
        dst[0] = src[0];
      } else {
        dst[0] = tent(src[0], src[0], src[1]);
        tent_row(&src[0].r, &src[1].r, &src[2].r, &dst[1].r, (bw - 2) * 3);
        dst[bw - 1] = tent(src[bw - 2], src[bw - 1], src[bw - 1]);
      }
    }
  }

  void PostFx3DPass::grade(const Job &job, int from, int to, uint8_t *glow_row) noexcept {
    const int w = job.w, bw = job.bw, bh = job.bh, top = from * downsample, h = std::min(to * downsample, job.h);
    const bool bloom = job.bloom, plain = job.plain;
    const unsigned bloom_q8 = job.bloom_q8, vignette_q8 = job.vignette_q8;
    const auto &red = job.red, &blue = job.blue;
    const auto &green = job.green;
    const auto row = [&](int y) { return job.row(y); };
    if(bloom) {
      for(int y = from; y < to; ++y) {
        const auto *above = blur_.data() + size_t(y > 0 ? y - 1 : 0) * bw;
        const auto *mid = blur_.data() + size_t(y) * bw;
        const auto *below = blur_.data() + size_t(y + 1 < bh ? y + 1 : bh - 1) * bw;
        auto *dst = bright_.data() + size_t(y) * bw;
        tent_row(&above->r, &mid->r, &below->r, &dst->r, bw * 3);
      }
    }
#if defined(__ARM_NEON)
    // Byte lanes hold every sum unless strong exposure and glow meet; that rare case stays scalar.
    const unsigned brightest = std::max({unsigned(red[31]), unsigned(green[63]), unsigned(blue[31])}) +
                               (bloom ? (63 * bloom_q8 + 128) >> 8 : 0);
    if(brightest <= 255) {
      uint8_t tables[3][64] = {};
      for(int i = 0; i < 32; ++i) { tables[0][i] = uint8_t(red[i]); tables[2][i] = uint8_t(blue[i]); }
      for(int i = 0; i < 64; ++i) tables[1][i] = uint8_t(green[i]);
      const auto load = [](const uint8_t *t) { return uint8x8x4_t{{vld1_u8(t), vld1_u8(t + 8), vld1_u8(t + 16), vld1_u8(t + 24)}}; };
      const uint8x8x4_t red_t = load(tables[0]), green_low = load(tables[1]), green_high = load(tables[1] + 32), blue_t = load(tables[2]);
      const uint8x8_t five = vdup_n_u8(31), six = vdup_n_u8(63), upper = vdup_n_u8(32);
      const uint16x8_t whole = vdupq_n_u16(256);
      const int wide = bw * downsample;
      uint8_t *const lit_r = glow_row, *const lit_g = lit_r + wide, *const lit_b = lit_g + wide;
      if(!bloom) std::memset(lit_r, 0, size_t(wide) * 3);
      for(int y = top; y < h; ++y) {
        if(bloom && y % downsample == 0) {
          const auto *glow = bright_.data() + size_t(y / downsample) * bw;
          for(int bx = 0; bx < bw; ++bx) {
            const auto spread = [&](uint8_t *lane, unsigned value) {
              const uint32_t four = ((value * bloom_q8 + 128) >> 8) * 0x01010101u;
              std::memcpy(lane + bx * downsample, &four, sizeof(four));
            };
            spread(lit_r, glow[bx].r); spread(lit_g, glow[bx].g); spread(lit_b, glow[bx].b);
          }
        }
        auto *pixels = row(y);
        const unsigned vy = vignette_q8 ? vignette_y_[y] : 0;
        const uint16_t *const rounding = fade_rounding[y & 7];
        const uint16x8_t rounding8 = vld1q_u16(rounding);
        int x = 0;
        for(; x + 8 <= w; x += 8) {
          if(plain && !vignette_q8) {
            uint32_t any[6];
            std::memcpy(any, lit_r + x, 8); std::memcpy(any + 2, lit_g + x, 8); std::memcpy(any + 4, lit_b + x, 8);
            if(!(any[0] | any[1] | any[2] | any[3] | any[4] | any[5])) continue;
          }
          const uint16x8_t p = vld1q_u16(pixels + x);
          uint8x8_t r = vand_u8(vmovn_u16(p), five), g = vand_u8(vshrn_n_u16(p, 5), six), b = vshrn_n_u16(p, 8);
          b = vshr_n_u8(b, 3);
          if(!plain) {
            r = vtbl4_u8(red_t, r);
            g = vtbx4_u8(vtbl4_u8(green_low, g), green_high, vsub_u8(g, upper));
            b = vtbl4_u8(blue_t, b);
          }
          r = vadd_u8(r, vld1_u8(lit_r + x)); g = vadd_u8(g, vld1_u8(lit_g + x)); b = vadd_u8(b, vld1_u8(lit_b + x));
          if(vignette_q8) {
            const uint16x8_t distance = vminq_u16(whole, vaddq_u16(vld1q_u16(vignette_x_.data() + x), vdupq_n_u16(uint16_t(vy))));
            const uint16x4_t strength = vdup_n_u16(uint16_t(vignette_q8));
            const uint16x8_t factor = vsubq_u16(whole, vcombine_u16(vrshrn_n_u32(vmull_u16(vget_low_u16(distance), strength), 8),
                                                                     vrshrn_n_u32(vmull_u16(vget_high_u16(distance), strength), 8)));
            r = vshrn_n_u16(vmlaq_u16(rounding8, vmovl_u8(r), factor), 8);
            g = vshrn_n_u16(vmlaq_u16(rounding8, vmovl_u8(g), factor), 8);
            b = vshrn_n_u16(vmlaq_u16(rounding8, vmovl_u8(b), factor), 8);
          }
          r = vmin_u8(r, five); g = vmin_u8(g, six); b = vmin_u8(b, five);
          vst1q_u16(pixels + x, vorrq_u16(vorrq_u16(vmovl_u8(r), vshll_n_u8(vshl_n_u8(g, 2), 3)), vshlq_n_u16(vmovl_u8(b), 11)));
        }
        for(; x < w; ++x) {
          const unsigned p = pixels[x];
          unsigned r = red[p & 31] + lit_r[x], g = green[(p >> 5) & 63] + lit_g[x], b = blue[p >> 11] + lit_b[x];
          if(vignette_q8) {
            const unsigned distance = std::min(256u, unsigned(vignette_x_[x]) + vy);
            const unsigned factor = 256 - ((distance * vignette_q8 + 128) >> 8);
            const unsigned half = rounding[x & 7];
            r = (r * factor + half) >> 8; g = (g * factor + half) >> 8; b = (b * factor + half) >> 8;
          }
          pixels[x] = uint16_t(std::min(r, 31u) | (std::min(g, 63u) << 5) | (std::min(b, 31u) << 11));
        }
      }
      return;
    }
#else
    (void)glow_row;
#endif
    if(!vignette_q8) {
      uint16_t red_p[32], green_p[64], blue_p[32];
      for(unsigned i = 0; i < 32; ++i) red_p[i] = std::min<uint16_t>(red[i], 31);
      for(unsigned i = 0; i < 64; ++i) green_p[i] = uint16_t(std::min<uint16_t>(green[i], 63) << 5);
      for(unsigned i = 0; i < 32; ++i) blue_p[i] = uint16_t(std::min<uint16_t>(blue[i], 31) << 11);
      if(!bloom) {
        for(int y = top; y < h; ++y) {
          auto *pixels = row(y);
          for(int x = 0; x < w; ++x) {
            const unsigned p = pixels[x];
            pixels[x] = uint16_t(red_p[p & 31] | green_p[(p >> 5) & 63] | blue_p[p >> 11]);
          }
        }
        return;
      }
      for(int y = top; y < h; ++y) {
        auto *pixels = row(y);
        const auto *glow = bright_.data() + size_t(y / downsample) * bw;
        for(int bx = 0; bx < bw; ++bx) {
          const int x0 = bx * downsample, x1 = std::min(x0 + downsample, w);
          const auto light = glow[bx];
          const unsigned gr = (light.r * bloom_q8 + 128) >> 8;
          const unsigned gg = (light.g * bloom_q8 + 128) >> 8;
          const unsigned gb = (light.b * bloom_q8 + 128) >> 8;
          if((gr | gg | gb) == 0) {
            if(plain) continue;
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
      return;
    }
    for(int y = top; y < h; ++y) {
      auto *pixels = row(y);
      const unsigned vy = vignette_y_[y];
      const uint16_t *const rounding = fade_rounding[y & 7];
      if(!bloom) {
        for(int x = 0; x < w; ++x) {
          const unsigned p = pixels[x];
          const unsigned distance = std::min(256u, unsigned(vignette_x_[x]) + vy);
          const unsigned factor = 256 - ((distance * vignette_q8 + 128) >> 8);
          const unsigned r = (red[p & 31] * factor + rounding[x & 7]) >> 8;
          const unsigned g = (green[(p >> 5) & 63] * factor + rounding[x & 7]) >> 8;
          const unsigned b = (blue[p >> 11] * factor + rounding[x & 7]) >> 8;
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
            const unsigned r = ((red[p & 31] + gr) * factor + rounding[x & 7]) >> 8;
            const unsigned g = ((green[(p >> 5) & 63] + gg) * factor + rounding[x & 7]) >> 8;
            const unsigned b = ((blue[p >> 11] + gb) * factor + rounding[x & 7]) >> 8;
            pixels[x] = uint16_t(std::min(r, 31u) | (std::min(g, 63u) << 5) | (std::min(b, 31u) << 11));
          }
        }
      }
    }
  }
BLIT3D_VARIANT_END
}
