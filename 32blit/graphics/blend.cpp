#include <cstdint>
#include <cstring>

#include "surface.hpp"

#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

#ifdef WIN32
#define __attribute__(A)
#endif

// note:
// for performance reasons none of the blending functions make any attempt
// to validate input, adhere to clipping, or source/destination bounds. it
// is assumed that all validation has been done by the caller.

namespace blit {

  __attribute__((always_inline)) inline uint32_t alpha(uint32_t a1, uint32_t a2) {
    return ((a1 + 1) * (a2 + 1)) >> 8;
  }

  __attribute__((always_inline)) inline uint32_t alpha(uint32_t a1, uint32_t a2, uint32_t a3) {
    return ((a1 + 1) * (a2 + 1) * (a3 + 1)) >> 16;
  }

  __attribute__((always_inline)) inline uint8_t blend(uint8_t s, uint8_t d, uint8_t a) {
    return d + ((a * (s - d) + 127) >> 8);
  }

  __attribute__((always_inline)) inline void blend_rgba_rgb(const Pen *s, uint8_t *d, uint8_t a, uint32_t c) {
    if (c == 1) {
      // fast case for single pixel draw
      *d = blend(s->r, *d, a); d++;
      *d = blend(s->g, *d, a); d++;
      *d = blend(s->b, *d, a); d++;
      return;
    }

    if (c <= 4) {
      // fast case for small number of pixels
      while (c--) {
        *d = blend(s->r, *d, a); d++;
        *d = blend(s->g, *d, a); d++;
        *d = blend(s->b, *d, a); d++;
      }
      return;
    }

    // create packed 32bit source
    // s32 now contains RGBA
    uint32_t s32 = *((uint32_t*)(s));
    // replace A with R so s32 is now RGBR
    s32 = (s32 & 0x00ffffff) | ((s32 & 0x000000ff) << 24);

    // if destination is not double-word aligned copy at most three bytes until it is
    uint8_t* de = d + c * 3;
    while (uintptr_t(d) & 0b11) {
      *d = blend((s32 & 0xff), *d, a); d++;
      // rotate the aligned rgbr/gbrg/brgb quad
      s32 >>= 8; s32 |= uint8_t(s32 & 0xff) << 24;
    }

    // destination is now double-word aligned
    if (d < de) {
      // get a double-word aligned pointer to the destination surface
      uint32_t *d32 = (uint32_t*)d;

      // copy four bytes at a time until we have fewer than four bytes remaining
      uint32_t c32 = uint32_t(de - d) >> 2;
      while (c32--) {
        uint32_t dd32 = *d32;

        *d32++ = blend((s32 & 0xff), (dd32 & 0xff), a) |
                (blend((s32 & 0xff00) >> 8, (dd32 & 0xff00) >> 8, a) << 8) |
                (blend((s32 & 0xff0000) >> 16, (dd32 & 0xff0000) >> 16, a) << 16) |
                (blend((s32 & 0xff000000) >> 24, (dd32 & 0xff000000) >> 24, a) << 24);

        // rotate the aligned rgbr/gbrg/brgb quad
        s32 >>= 8; s32 |= uint8_t(s32 & 0xff) << 24;
      }

      // copy the trailing bytes as needed
      d = (uint8_t*)d32;
      while (d < de) {
        *d = blend((s32 & 0xff), *d, a); s32 >>= 8; d++;
      }
    }
  }

  __attribute__((always_inline)) inline void copy_rgba_rgb(const Pen* s, uint8_t *d, uint32_t c) {
    if (c == 1) {
      // fast case for single pixel draw
      *(d + 0) = s->r; *(d + 1) = s->g; *(d + 2) = s->b;
      return;
    }

    if (c <= 4) {
      // fast case for small number of pixels
      do {
        *(d + 0) = s->r; *(d + 1) = s->g; *(d + 2) = s->b; d += 3;
      } while (--c);
      return;
    }

    // create packed 32bit source
    // s32 now contains RGBA
    uint32_t s32 = *((uint32_t*)(s));
    // replace A with R so s32 is now RGBR
    s32 = (s32 & 0x00ffffff) | ((s32 & 0x000000ff) << 24);

    // if destination is not double-word aligned copy at most three bytes until it is
    uint8_t* de = d + c * 3;
    while (uintptr_t(d) & 0b11) {
      *d = s32 & 0xff; d++;
      // rotate the aligned rgbr/gbrg/brgb quad
      s32 >>= 8; s32 |= uint8_t(s32 & 0xff) << 24;
    }

    // destination is now double-word aligned
    if (d < de) {
      // get a double-word aligned pointer to the destination surface
      uint32_t *d32 = (uint32_t*)d;

      // copy four bytes at a time until we have fewer than four bytes remaining
      uint32_t c32 = uint32_t(de - d) >> 2;
      while (c32--) {
        *d32++ = s32;
        // rotate the aligned rgbr/gbrg/brgb quad
        s32 >>= 8; s32 |= uint8_t(s32 & 0xff) << 24;
      }

      // copy the trailing bytes as needed
      d = (uint8_t*)d32;
      while (d < de) {
        *d = (s32 & 0xff); s32 >>= 8; d++;
      }
    }
  }

  __attribute__((always_inline)) inline uint16_t pack_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (r >> 3) | ((g >> 2) << 5) | ((b >> 3) << 11);
  }

  __attribute__((always_inline)) inline void unpack_rgb565(uint16_t rgb565, uint8_t &r, uint8_t &g, uint8_t &b) {
    r =  rgb565        & 0x1F; r = r << 3;
    g = (rgb565 >>  5) & 0x3F; g = g << 2;
    b = (rgb565 >> 11) & 0x1F; b = b << 3;
  }

  __attribute__((always_inline)) inline void blend_rgba_rgb565(const Pen *s, uint8_t *d, uint8_t a, uint32_t c) {
    auto *d16 = (uint16_t *)d;
    uint8_t r, g, b;

    if (c == 1) {
      // fast case for single pixel draw
      unpack_rgb565(*d16, r, g, b);
      *d16 = pack_rgb565(blend(s->r, r, a), blend(s->g, g, a), blend(s->b, b, a));
      return;
    }

    // align
    auto de = d16 + c;
    if (uintptr_t(d) & 0b10) {
      unpack_rgb565(*d16, r, g, b);
      *d16++ = pack_rgb565(blend(s->r, r, a), blend(s->g, g, a), blend(s->b, b, a));
    }

    // destination is now aligned
    uint32_t *d32 = (uint32_t*)d16;

    // copy four bytes at a time until we have fewer than four bytes remaining
    uint32_t c32 = uint32_t(de - d16) >> 1;
    while (c32--) {
      uint8_t r2, g2, b2;

      unpack_rgb565(*d32, r, g, b);
      unpack_rgb565(*d32 >> 16, r2, g2, b2);

      *d32++ = pack_rgb565(blend(s->r, r, a), blend(s->g, g, a), blend(s->b, b, a))
             | pack_rgb565(blend(s->r, r2, a), blend(s->g, g2, a), blend(s->b, b2, a)) << 16;
    }

    // copy the trailing bytes as needed
    d16 = (uint16_t*)d32;
    if (d16 < de) {
      unpack_rgb565(*d16, r, g, b);
      *d16 = pack_rgb565(blend(s->r, r, a), blend(s->g, g, a), blend(s->b, b, a));
    }
  }

  __attribute__((always_inline)) inline void copy_rgba_rgb565(const Pen* s, uint8_t *d, uint32_t c) {
    auto *d16 = (uint16_t *)d;
    uint16_t s16 = pack_rgb565(s->r, s->g, s->b);

    if (c == 1) {
      // fast case for single pixel draw
      *d16 = s16;
      return;
    }

    // align
    auto de = d16 + c;
    if (uintptr_t(d) & 0b10)
      *d16++ = s16;

    // destination is now aligned
    uint32_t *d32 = (uint32_t*)d16;

    // create packed 32bit source
    uint32_t s32 = s16 | (s16 << 16);

    // copy four bytes at a time until we have fewer than four bytes remaining
    uint32_t c32 = uint32_t(de - d16) >> 1;
    while (c32--)
      *d32++ = s32;

    // copy the trailing bytes as needed
    d16 = (uint16_t*)d32;
    if (d16 < de)
      *d16 = s16;
  }
  namespace {
    // RGBA storage is straight (unassociated) alpha. Preserve source colour on
    // a transparent destination, and normalize only when both pixels contribute.
    // These divide exactly by 255 (and by the combined coverage) because RGBA results are
    // stored and composited again; the RGB/RGB565 paths above keep the faster `>> 8`
    // approximation on purpose, since their output is final and never re-blended.
    inline void rgba_source_over(const Pen &source, uint8_t *dest, uint32_t a) {
      if(!a) return;
      if(a == 255 || !dest[3]) {
        dest[0] = source.r; dest[1] = source.g; dest[2] = source.b;
        dest[3] = static_cast<uint8_t>(a);
        return;
      }
      const uint32_t inverse = 255 - a;
      if(dest[3] == 255) {
        dest[0] = static_cast<uint8_t>((source.r * a + dest[0] * inverse + 127) / 255);
        dest[1] = static_cast<uint8_t>((source.g * a + dest[1] * inverse + 127) / 255);
        dest[2] = static_cast<uint8_t>((source.b * a + dest[2] * inverse + 127) / 255);
        return;
      }
      const uint32_t remaining = dest[3] * inverse;
      const uint32_t incoming = a * 255;
      const uint32_t total = incoming + remaining;
      dest[0] = static_cast<uint8_t>((source.r * incoming + dest[0] * remaining + total / 2) / total);
      dest[1] = static_cast<uint8_t>((source.g * incoming + dest[1] * remaining + total / 2) / total);
      dest[2] = static_cast<uint8_t>((source.b * incoming + dest[2] * remaining + total / 2) / total);
      dest[3] = static_cast<uint8_t>((total + 127) / 255);
    }

    inline uint32_t rgba_alpha(uint32_t value, uint32_t multiplier) {
      return (value * multiplier + 127) / 255;
    }
  }


  void RGBA_RGBA(const Pen* pen, const Surface* dest, uint32_t off, uint32_t cnt) {
    if(!cnt || !pen->a || !dest->alpha) return;
    uint8_t *d = dest->data + off * 4;
    const uint8_t *m = dest->mask ? dest->mask->data + off : nullptr;
    const uint32_t a = rgba_alpha(pen->a, dest->alpha);
    if(!a) return;
    for(uint32_t i = 0; i < cnt; ++i, d += 4)
      rgba_source_over(*pen, d, m ? rgba_alpha(a, *m++) : a);
  }

  void RGBA_RGB(const Pen* pen, const Surface* dest, uint32_t off, uint32_t c) {
    if(!pen->a) return;

    uint8_t* d = dest->data + (off * 3);
    uint8_t* m = dest->mask ? dest->mask->data + off : nullptr;

    uint16_t a = alpha(pen->a, dest->alpha);
    if (!m) {
      // no mask
      if (a >= 255) {
        // no alpha, just copy
        copy_rgba_rgb(pen, d, c);
      }
      else {
        // alpha, blend
        blend_rgba_rgb(pen, d, a, c);
      }
    } else {
      // mask enabled, slow blend
      do {
        uint16_t ma = alpha(a, *m++);
        blend_rgba_rgb(pen, d, ma, 1);
        d += 3;
      } while (--c);
    }
  }

  void RGBA_RGB565(const Pen* pen, const Surface* dest, uint32_t off, uint32_t c) {
    if(!pen->a) return;

    uint8_t* d = dest->data + (off * 2);
    uint8_t* m = dest->mask ? dest->mask->data + off : nullptr;

    uint16_t a = alpha(pen->a, dest->alpha);
    if (!m) {
      // no mask
      if (a >= 255) {
        // no alpha, just copy
        copy_rgba_rgb565(pen, d, c);
      }
      else {
        // alpha, blend
        blend_rgba_rgb565(pen, d, a, c);
      }
    } else {
      // mask enabled, slow blend
      do {
        uint16_t ma = alpha(a, *m++);
        blend_rgba_rgb565(pen, d, ma, 1);
        d += 2;
      } while (--c);
    }
  }

  void P_P(const Pen* pen, const Surface* dest, uint32_t off, uint32_t cnt) {
    uint8_t* d = dest->data + off;
    uint8_t transparent = dest->transparent_index;

    do {
      if (pen->a != transparent) {
        *d = pen->a;
      }
      d++;
    } while (--cnt);
  }

  void M_M(const Pen* pen, const Surface* dest, uint32_t off, uint32_t cnt) {
    uint8_t* d = dest->data + off;

    do {
      *d = blend(pen->a, *d, dest->alpha); d++;
    } while (--cnt);
  }


  void RGBA_RGBA(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step) {
    if(!cnt || !dest->alpha) return;
    const uint8_t *s = src->data + soff * src->pixel_stride;
    uint8_t *d = dest->data + doff * 4;
    const uint8_t *m = dest->mask ? dest->mask->data + doff : nullptr;
    for(uint32_t i = 0; i < cnt; ++i, s += src->pixel_stride * src_step, d += 4) {
      // RGB has no fourth byte; do not borrow alpha from the next pixel.
      const Pen source = src->palette ? src->palette[*s] :
                         Pen(s[0], s[1], s[2], src->format == PixelFormat::RGB ? 255 : s[3]);
      const uint32_t a = rgba_alpha(source.a, dest->alpha);
      rgba_source_over(source, d, m ? rgba_alpha(a, *m++) : a);
    }
  }

  void RGBA_RGB(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step) {
    uint8_t* s = src->palette ? src->data + soff : src->data + (soff * src->pixel_stride);
    uint8_t* d = dest->data + (doff * 3);
    uint8_t* m = dest->mask ? dest->mask->data + doff : nullptr;

    do {
      Pen *pen = src->palette ? &src->palette[*s] : (Pen *)s;

      uint16_t a = src->format == PixelFormat::RGB ? 255 : pen->a;
      a = m ? alpha(a, *m++, dest->alpha) : alpha(a, dest->alpha);

      if (a >= 255) {
        *d++ = pen->r; *d++ = pen->g; *d++ = pen->b;
      } else if (a > 1) {
        *d = blend(pen->r, *d, a); d++;
        *d = blend(pen->g, *d, a); d++;
        *d = blend(pen->b, *d, a); d++;
      }else{
        d += 3;
      }

      s += (src->pixel_stride) * src_step;
    } while (--cnt);
  }

  namespace {
    // One row of RGBA pixels in order onto RGB565, with no mask and full surface alpha. Gives the
    // same pixels as the general loop below; overlays are mostly empty, so empty runs go in groups.
    void rgba_row_rgb565(const uint8_t *s, uint16_t *d, uint32_t cnt) {
      while(cnt) {
#if defined(__ARM_NEON)
        while(cnt >= 16) {
          // Reading a full-screen overlay misses the cache on every group; half a kilobyte ahead is in time.
          __builtin_prefetch(s + 512);
          const uint8x16_t any = vorrq_u8(vorrq_u8(vld1q_u8(s), vld1q_u8(s + 16)), vorrq_u8(vld1q_u8(s + 32), vld1q_u8(s + 48)));
          const uint32x2_t pair = vreinterpret_u32_u8(vorr_u8(vget_low_u8(any), vget_high_u8(any)));
          if((vget_lane_u32(pair, 0) | vget_lane_u32(pair, 1)) >> 24) break;
          s += 64; d += 16; cnt -= 16;
        }
#endif
        while(cnt >= 4) {
          uint32_t p[4];
          memcpy(p, s, sizeof(p));
          if((p[0] | p[1] | p[2] | p[3]) >> 24) break;
          s += 16; d += 4; cnt -= 4;
        }
#if defined(__ARM_NEON)
        if(cnt >= 8) {
          const uint8x8x4_t p = vld4_u8(s);
          const uint16x8_t under = vld1q_u16(d);
          const uint8x8_t r = vshl_n_u8(vmovn_u16(under), 3);
          const uint8x8_t g = vand_u8(vshrn_n_u16(under, 3), vdup_n_u8(0xfc));
          const uint8x8_t b = vand_u8(vshrn_n_u16(under, 8), vdup_n_u8(0xf8));
          // d + ((a * (s - d) + 127) >> 8) with a = alpha + 1, rearranged to stay unsigned.
          const uint8x8_t a = vadd_u8(p.val[3], vdup_n_u8(1)), rest = vmvn_u8(p.val[3]);
          const uint16x8_t half = vdupq_n_u16(127);
          const uint16x8_t rs = vmlal_u8(vmlal_u8(half, r, rest), p.val[0], a);
          const uint16x8_t gs = vmlal_u8(vmlal_u8(half, g, rest), p.val[1], a);
          const uint16x8_t bs = vmlal_u8(vmlal_u8(half, b, rest), p.val[2], a);
          const uint16x8_t mixed = vsriq_n_u16(vsriq_n_u16(bs, gs, 5), rs, 11);
          const uint16x8_t solid = vsriq_n_u16(vsriq_n_u16(vshll_n_u8(p.val[2], 8), vshll_n_u8(p.val[1], 8), 5), vshll_n_u8(p.val[0], 8), 11);
          const uint8x8_t copy8 = vcge_u8(p.val[3], vdup_n_u8(254)), keep8 = vceq_u8(p.val[3], vdup_n_u8(0));
          const uint16x8_t copy = vreinterpretq_u16_s16(vmovl_s8(vreinterpret_s8_u8(copy8)));
          const uint16x8_t keep = vreinterpretq_u16_s16(vmovl_s8(vreinterpret_s8_u8(keep8)));
          vst1q_u16(d, vbslq_u16(keep, under, vbslq_u16(copy, solid, mixed)));
          s += 32; d += 8; cnt -= 8;
          continue;
        }
#endif
        for(uint32_t n = cnt < 4 ? cnt : 4; n; --n, --cnt, s += 4, ++d) {
          const uint32_t a = s[3] + 1u;
          if(a >= 255) *d = pack_rgb565(s[0], s[1], s[2]);
          else if(a > 1) {
            uint8_t r, g, b;
            unpack_rgb565(*d, r, g, b);
            *d = pack_rgb565(blend(s[0], r, a), blend(s[1], g, a), blend(s[2], b, a));
          }
        }
      }
    }
  }

  void RGBA_RGB565(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step) {
    uint8_t* s = src->palette ? src->data + soff : src->data + (soff * src->pixel_stride);
    uint8_t* d = dest->data + (doff * 2);
    uint8_t* m = dest->mask ? dest->mask->data + doff : nullptr;

    auto d16 = (uint16_t *)d;

    if(src->format == PixelFormat::RGBA && !src->palette && !m && dest->alpha == 255 && src_step == 1) {
      rgba_row_rgb565(s, d16, cnt);
      return;
    }

    do {
      Pen *pen = src->palette ? &src->palette[*s] : (Pen *)s;

      uint16_t a = src->format == PixelFormat::RGB ? 255 : pen->a;
      a = m ? alpha(a, *m++, dest->alpha) : alpha(a, dest->alpha);

      if (a >= 255) {
        *d16++ = pack_rgb565(pen->r, pen->g, pen->b);
      } else if (a > 1) {
        uint8_t r, g, b;
        unpack_rgb565(*d16, r, g, b);
        *d16++ = pack_rgb565(blend(pen->r, r, a), blend(pen->g, g, a), blend(pen->b, b, a));
      }else{
        d16++;
      }

      s += (src->pixel_stride) * src_step;
    } while (--cnt);
  }

  void P_P(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step) {
    uint8_t *s = src->data + soff;
    uint8_t *d = dest->data + doff;
    uint8_t transparent = dest->transparent_index;

    do {
      if (*s != transparent) {
        *d = *s;
      }
      d++; s += src_step;
    } while (--cnt);
  }

  void M_M(const Surface* src, uint32_t soff, const Surface* dest, uint32_t doff, uint32_t cnt, int32_t src_step) {
    uint8_t *s = src->data + soff;
    uint8_t *d = dest->data + doff;

    do {
      *d = blend(*s, *d, dest->alpha); d++;
      s += src_step;
    } while (--cnt);
  }

  Pen get_pen_rgb(const Surface *surf, uint32_t offset) {
    auto ptr = surf->data + offset * 3;
    return {ptr[0], ptr[1], ptr[2]};
  }

  Pen get_pen_rgba(const Surface *surf, uint32_t offset) {
    auto ptr = surf->data + offset * 4;
    return *(Pen *)ptr;
  }

  Pen get_pen_p(const Surface *surf, uint32_t offset) {
    auto ptr = surf->data + offset;
    return surf->palette[*ptr];
  }

  Pen get_pen_m(const Surface *surf, uint32_t offset) {
    auto ptr = surf->data + offset;
    // mask is just alpha
    return {*ptr};
  }

  Pen get_pen_rgb565(const Surface *surf, uint32_t offset) {
    auto ptr = surf->data + offset * 2;

    auto rgb565 = *(uint16_t *)ptr;
    uint8_t r, g, b;
    unpack_rgb565(rgb565, r, g, b);
    return {r, g, b};
  }
}
