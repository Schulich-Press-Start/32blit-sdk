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
      for(int by = 0; by < bh; ++by) for(int bx = 0; bx < bw; ++bx) {
        const int x0 = bx * downsample, x1 = std::min(x0 + downsample, w);
        const int y0 = by * downsample, y1 = std::min(y0 + downsample, h);
        unsigned rr = 0, gg = 0, bb = 0;
        for(int y = y0; y < y1; ++y) {
          auto *pixels = row(y);
          for(int x = x0; x < x1; ++x) {
            const unsigned p = pixels[x];
            const unsigned r = p & 31, g = (p >> 5) & 63, b = p >> 11;
            const unsigned light = std::max({(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)});
            if(light > threshold) { rr += r; gg += g; bb += b; }
          }
        }
        const unsigned n = unsigned((x1 - x0) * (y1 - y0));
        bright_[size_t(by) * bw + bx] = {uint8_t((rr + n/2) / n), uint8_t((gg + n/2) / n), uint8_t((bb + n/2) / n)};
      }
      const auto tent = [](Light a, Light c, Light b) -> Light {
        return {uint8_t((a.r + c.r*2 + b.r + 2) >> 2), uint8_t((a.g + c.g*2 + b.g + 2) >> 2),
                uint8_t((a.b + c.b*2 + b.b + 2) >> 2)};
      };
      for(int y = 0; y < bh; ++y) for(int x = 0; x < bw; ++x) {
        const size_t base = size_t(y) * bw;
        blur_[base+x] = tent(bright_[base+std::max(0,x-1)],bright_[base+x],bright_[base+std::min(bw-1,x+1)]);
      }
      for(int y = 0; y < bh; ++y) for(int x = 0; x < bw; ++x)
        bright_[size_t(y)*bw+x] = tent(blur_[size_t(std::max(0,y-1))*bw+x],blur_[size_t(y)*bw+x],blur_[size_t(std::min(bh-1,y+1))*bw+x]);
    }
    uint16_t red[32], green[64], blue[32];
    const auto grade = [&](auto &table, unsigned tint) {
      const unsigned gain = unsigned(std::lround(fx.exposure * tint * (256.f / 255.f)));
      for(unsigned i = 0; i < sizeof(table)/sizeof(table[0]); ++i) table[i] = uint16_t((i*gain+128)>>8);
    };
    grade(red, fx.tint_r); grade(green, fx.tint_g); grade(blue, fx.tint_b);
    if(!bloom && !vignette_q8) {
      for(auto &value:red) value=std::min<uint16_t>(value,31);
      for(auto &value:green) value=uint16_t(std::min<uint16_t>(value,63)<<5);
      for(auto &value:blue) value=uint16_t(std::min<uint16_t>(value,31)<<11);
      for(int y=0;y<h;++y) {
        auto *pixels=row(y);
        for(int x=0;x<w;++x) {
          const unsigned p=pixels[x];
          pixels[x]=uint16_t(red[p&31] | green[(p>>5)&63] | blue[p>>11]);
        }
      }
      return true;
    }
    for(int y = 0; y < h; ++y) {
      auto *pixels = row(y);
      const auto *glow = bright_.data() + size_t(y/downsample)*bw;
      for(int x = 0; x < w; ++x) {
        const unsigned p = pixels[x];
        unsigned r = red[p & 31], g = green[(p >> 5) & 63], b = blue[p >> 11];
        if(bloom) {
          const auto &light = glow[x/downsample];
          r += (light.r*bloom_q8+128)>>8; g += (light.g*bloom_q8+128)>>8; b += (light.b*bloom_q8+128)>>8;
        }
        if(vignette_q8) {
          const unsigned distance = std::min(256u, unsigned(vignette_x_[x]) + vignette_y_[y]);
          const unsigned factor = 256 - ((distance*vignette_q8+128)>>8);
          r = (r*factor+128)>>8; g = (g*factor+128)>>8; b = (b*factor+128)>>8;
        }
        pixels[x] = uint16_t(std::min(r,31u) | (std::min(g,63u)<<5) | (std::min(b,31u)<<11));
      }
    }
    return true;
  }
BLIT3D_VARIANT_END
}
