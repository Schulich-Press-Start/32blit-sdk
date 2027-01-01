#pragma once

#include <cstdint>
#include <type_traits>
#include <utility>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#include <arm_neon.h>
#define BLIT3D_TEXTURED_NEON 1
#else
#define BLIT3D_TEXTURED_NEON 0
#endif

// The rasterizer expands these once per kind of triangle. Called, they would spill every live float.
#if defined(__GNUC__)
#define BLIT3D_SPAN_INLINE inline __attribute__((always_inline))
#else
#define BLIT3D_SPAN_INLINE inline
#endif

namespace sdk::textured_span_detail {

// One already perspective-subdivided chunk. The renderer still computes the
// original float endpoints and resets depth/light at every <=16-pixel boundary.
struct State {
    int32_t z, u, v, r, g, b;
};
struct Steps {
    int32_t z, u, v, r, g, b;
};
struct Texture {
    const uint16_t* data;
    uint32_t shift, mask_u, mask_v;
};
struct Weights {
    // Already lmScale5/lmScale6-expanded flat weights.
    uint32_t r, g, b;
};

inline uint16_t depth_value(int32_t z) noexcept {
    // Clamp to the 15-bit Z-buffer range so far-plane rounding below 0 never wraps to 0xffff.
    if (z <= 0) return 0;
    const uint32_t d = static_cast<uint32_t>(z >> 14);
    return static_cast<uint16_t>(d > 0x7fffu ? 0x7fffu : d);
}
inline bool depth_pass(uint16_t d, uint16_t stored) noexcept {
    return d > (stored & 0x7fffu);
}
inline uint32_t texture_address(int32_t u, int32_t v, const Texture& tex) noexcept {
    const uint32_t tu = static_cast<uint32_t>(u >> 16) & tex.mask_u;
    const uint32_t tv = static_cast<uint32_t>(v >> 16) & tex.mask_v;
    return (tv << tex.shift) | tu;
}
inline uint16_t light_flat(uint16_t color, const Weights& w) noexcept {
    return static_cast<uint16_t>(((((color >> 11) * w.r + 16) >> 5) << 11) |
        (((((color >> 5) & 63u) * w.g + 32) >> 6) << 5) |
        (((color & 31u) * w.b + 16) >> 5));
}
inline uint32_t gradient_weight(int32_t fixed, int32_t maximum, int shift) noexcept {
    const int32_t channel = fixed >> 16;
    const uint32_t clamped = channel < 0 ? 0u :
        static_cast<uint32_t>(channel > maximum ? maximum : channel);
    return clamped + (clamped >> shift);
}
inline uint16_t light_gradient(uint16_t color, const State& s) noexcept {
    return light_flat(color, {gradient_weight(s.r, 31, 4),
        gradient_weight(s.g, 63, 5), gradient_weight(s.b, 31, 4)});
}

template<bool Flat>
inline void advance(State& s, const Steps& step, uint32_t count = 1) noexcept {
    // Unsigned intermediates avoid introducing overflow in count*step when all
    // the original successive signed additions are representable.
    s.z = static_cast<int32_t>(static_cast<uint32_t>(s.z) + static_cast<uint32_t>(step.z) * count);
    s.u = static_cast<int32_t>(static_cast<uint32_t>(s.u) + static_cast<uint32_t>(step.u) * count);
    s.v = static_cast<int32_t>(static_cast<uint32_t>(s.v) + static_cast<uint32_t>(step.v) * count);
    if constexpr (!Flat) {
        s.r = static_cast<int32_t>(static_cast<uint32_t>(s.r) + static_cast<uint32_t>(step.r) * count);
        s.g = static_cast<int32_t>(static_cast<uint32_t>(s.g) + static_cast<uint32_t>(step.g) * count);
        s.b = static_cast<int32_t>(static_cast<uint32_t>(s.b) + static_cast<uint32_t>(step.b) * count);
    }
}

template<bool Flat>
inline void write_pixel(uint16_t* depth, uint16_t* frame, uint16_t d,
                        const State& s, const Texture& tex, const Weights& w) noexcept {
    // Clear the old shadow flag before fetching the accepted texel.
    *depth = d;
    const uint16_t color = tex.data[texture_address(s.u, s.v, tex)];
    if constexpr (Flat)
        *frame = light_flat(color, w);
    else
        *frame = light_gradient(color, s);
}

// As in the original restricted rasterizer, texture, depth and frame storage
// are disjoint. No alignment requirements beyond ordinary uint16_t alignment.
// Only [0,count) is read/written; rejected pixels never read texture storage.
template<bool Flat>
inline void draw_reference(uint16_t*& depth, uint16_t*& frame, int count,
                           State& s, const Steps& step, const Texture& tex,
                           const Weights& w) noexcept {
    for (int i = 0; i < count; ++i) {
        const uint16_t d = depth_value(s.z);
        if (depth_pass(d, *depth))
            write_pixel<Flat>(depth, frame, d, s, tex, w);
        advance<Flat>(s, step);
        ++depth;
        ++frame;
    }
}

#if BLIT3D_TEXTURED_NEON
// All four lanes are made from integer additions, never float/recriprocal
// approximations. No stack staging arrays for UVs, texels or light weights.
inline int32x4_t progression4(int32_t value, int32_t step) noexcept {
    alignas(16) static constexpr int32_t lanes[4] = {0, 1, 2, 3};
    return vmlaq_n_s32(vdupq_n_s32(value), vld1q_s32(lanes), step);
}
inline uint16x4_t depths4(int32_t z, int32_t step) noexcept {
    return vmin_u16(vqshrun_n_s32(progression4(z, step), 14), vdup_n_u16(0x7fff));
}
inline uint16x4_t depth_pass4(uint16x4_t d, const uint16_t* depth) noexcept {
    return vcgt_u16(d, vand_u16(vld1_u16(depth), vdup_n_u16(0x7fff)));
}
inline uint32x4_t addresses4(const State& s, const Steps& step, const Texture& tex) noexcept {
    const uint32x4_t u = vandq_u32(vreinterpretq_u32_s32(vshrq_n_s32(progression4(s.u, step.u), 16)),
                                  vdupq_n_u32(tex.mask_u));
    const uint32x4_t v = vandq_u32(vreinterpretq_u32_s32(vshrq_n_s32(progression4(s.v, step.v), 16)),
                                  vdupq_n_u32(tex.mask_v));
    return vorrq_u32(u, vshlq_u32(v, vdupq_n_s32(static_cast<int32_t>(tex.shift))));
}
inline uint16x4_t gather4(uint32x4_t address, const uint16_t* data) noexcept {
    uint16x4_t color = vdup_n_u16(data[vgetq_lane_u32(address, 0)]);
    color = vset_lane_u16(data[vgetq_lane_u32(address, 1)], color, 1);
    color = vset_lane_u16(data[vgetq_lane_u32(address, 2)], color, 2);
    return vset_lane_u16(data[vgetq_lane_u32(address, 3)], color, 3);
}
inline uint16x4_t light4(uint16x4_t color, uint16x4_t rw, uint16x4_t gw, uint16x4_t bw) noexcept {
    const uint16x4_t r = vshr_n_u16(vadd_u16(vmul_u16(vshr_n_u16(color, 11), rw), vdup_n_u16(16)), 5);
    const uint16x4_t g = vshr_n_u16(vadd_u16(vmul_u16(vand_u16(vshr_n_u16(color, 5), vdup_n_u16(63)), gw),
                                           vdup_n_u16(32)), 6);
    const uint16x4_t b = vshr_n_u16(vadd_u16(vmul_u16(vand_u16(color, vdup_n_u16(31)), bw),
                                           vdup_n_u16(16)), 5);
    return vorr_u16(vorr_u16(vshl_n_u16(r, 11), vshl_n_u16(g, 5)), b);
}
inline uint16x4_t light_flat4(uint16x4_t color, const Weights& w) noexcept {
    return light4(color, vdup_n_u16(static_cast<uint16_t>(w.r)),
        vdup_n_u16(static_cast<uint16_t>(w.g)), vdup_n_u16(static_cast<uint16_t>(w.b)));
}
template<int Maximum, int Shift>
inline uint16x4_t gradient_weights4(int32_t value, int32_t step) noexcept {
    const uint32x4_t channel = vreinterpretq_u32_s32(vminq_s32(vmaxq_s32(
        vshrq_n_s32(progression4(value, step), 16), vdupq_n_s32(0)), vdupq_n_s32(Maximum)));
    return vmovn_u32(vaddq_u32(channel, vshrq_n_u32(channel, Shift)));
}
inline uint16x4_t light_gradient4(uint16x4_t color, const State& s, const Steps& step) noexcept {
    return light4(color, gradient_weights4<31, 4>(s.r, step.r),
        gradient_weights4<63, 5>(s.g, step.g), gradient_weights4<31, 4>(s.b, step.b));
}

#endif

}

namespace sdk::mapped_span_detail {
using namespace textured_span_detail;

template<class Policy, class = void> struct is_sampled_policy : std::false_type {};
template<class Policy> struct is_sampled_policy<Policy, std::void_t<decltype(std::declval<const Policy &>().color())>>
  : std::true_type {};

// UVs are already advanced by State for this policy; no separate cursor exists.
// Policies either name a texel address (one()/four()) or, when `sampled`, return a
// filtered colour (color()); sampled policies use the scalar loop.
struct FixedAddresses {
  static constexpr bool fixed = true;
  const State &state;
  const Steps &steps;
  const Texture &texture;
  uint32_t one() const noexcept { return texture_address(state.u, state.v, texture); }
  void advance(unsigned) noexcept {}
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
  uint32x4_t four() const noexcept { return addresses4(state, steps, texture); }
  // Linear steps stay in the integer registers, where the loads need the addresses: computing them
  // in NEON makes every texel wait for a transfer back.
  uint16x4_t texels() const noexcept {
    const uint32_t down = 16 - texture.shift, rows = texture.mask_v << texture.shift, columns = texture.mask_u;
    const uint32_t du = static_cast<uint32_t>(steps.u), dv = static_cast<uint32_t>(steps.v);
    uint32_t u = static_cast<uint32_t>(state.u), v = static_cast<uint32_t>(state.v);
    const auto next = [&] {
      const uint16_t *from = texture.data + (((v >> down) & rows) | ((u >> 16) & columns));
      u += du;
      v += dv;
      return from;
    };
    uint16x4_t colors = vld1_dup_u16(next());
    colors = vld1_lane_u16(next(), colors, 1);
    colors = vld1_lane_u16(next(), colors, 2);
    return vld1_lane_u16(next(), colors, 3);
  }
#endif
};

template<bool Flat, class Addresses>
BLIT3D_SPAN_INLINE void draw_scalar_with_addresses(uint16_t *&depth, uint16_t *&frame, int count,
    State &state, const Steps &steps, const Texture &texture,
    const Weights &weights, Addresses &addresses) noexcept {
  if constexpr (Addresses::fixed) {
    draw_reference<Flat>(depth, frame, count, state, steps, texture, weights);
  } else {
    while(count-- > 0) {
      const uint16_t value = depth_value(state.z);
      if(depth_pass(value, *depth)) {
        *depth = value;
        uint16_t color;
        if constexpr (is_sampled_policy<Addresses>::value) color = addresses.color();
        else color = texture.data[addresses.one()];
        if constexpr (Flat) *frame = light_flat(color, weights);
        else *frame = light_gradient(color, state);
      }
      textured_span_detail::advance<Flat>(state, steps);
      addresses.advance(1);
      ++depth;
      ++frame;
    }
  }
}

// Nearest cutouts use the same address policies but only commit color and depth
// after both tests. A hole must leave even a stored shadow receiver flag intact.
template<bool Flat, class Addresses>
inline void draw_cutout(uint16_t *&depth, uint16_t *&frame, int count,
    State &state, const Steps &steps, const Texture &texture,
    const Weights &weights, Addresses &addresses, const uint8_t *coverage) noexcept {
  while(count-- > 0) {
    const uint16_t value = depth_value(state.z);
    if(depth_pass(value, *depth)) {
      const uint32_t index = addresses.one();
      if(coverage[index] >= 128) {
        *depth = value;
        const uint16_t color = texture.data[index];
        if constexpr (Flat) *frame = light_flat(color, weights);
        else *frame = light_gradient(color, state);
      }
    }
    textured_span_detail::advance<Flat>(state, steps);
    addresses.advance(1);
    ++depth;
    ++frame;
  }
}

// Address generation is independent of depth, RGB565 lighting and span tails.
// A fully rejected group never computes UVs or reads texture storage.
template<bool Flat, class Addresses>
BLIT3D_SPAN_INLINE void draw_with_addresses(uint16_t *&depth, uint16_t *&frame, int count,
    State &state, const Steps &steps, const Texture &texture,
    const Weights &weights, Addresses &addresses) noexcept {
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
  if constexpr (!is_sampled_policy<Addresses>::value)
  while(count >= 4) {
    const uint16x4_t values = depths4(state.z, steps.z);
    const uint16x4_t pass = depth_pass4(values, depth);
    const uint64_t mask = vget_lane_u64(vreinterpret_u64_u16(pass), 0);
    if(mask == UINT64_MAX) {
      vst1_u16(depth, values);
      uint16x4_t colors;
      if constexpr (Addresses::fixed) colors = addresses.texels();
      else colors = gather4(addresses.four(), texture.data);
      if constexpr (Flat) vst1_u16(frame, light_flat4(colors, weights));
      else vst1_u16(frame, light_gradient4(colors, state, steps));
    } else if(mask != 0) {
      break;
    }
    textured_span_detail::advance<Flat>(state, steps, 4);
    addresses.advance(4);
    depth += 4;
    frame += 4;
    count -= 4;
  }
#endif
  draw_scalar_with_addresses<Flat>(depth, frame, count, state, steps, texture, weights, addresses);
}
}

namespace sdk::textured_span_detail {
template<bool Flat>
BLIT3D_SPAN_INLINE void draw_selected(uint16_t*& depth, uint16_t*& frame, int count,
    State& state, const Steps& steps, const Texture& texture,
    const Weights& weights) noexcept {
    sdk::mapped_span_detail::FixedAddresses addresses{state,steps,texture};
    sdk::mapped_span_detail::draw_with_addresses<Flat>(depth,frame,count,state,steps,texture,weights,addresses);
}


inline constexpr bool selected_neon = BLIT3D_TEXTURED_NEON != 0;
}

#undef BLIT3D_TEXTURED_NEON
#undef BLIT3D_SPAN_INLINE
