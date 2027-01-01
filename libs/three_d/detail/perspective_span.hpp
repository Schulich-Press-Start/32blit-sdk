#pragma once

#include <cmath>
#include <cstdint>
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#include <arm_neon.h>
#endif

// Keep float-to-fixed RGB origins identical in scalar and SIMD raster paths.
// A contracted multiply-add can cross a fixed-point integer threshold. Limit
// the rounding policy to this shared calculation, not depth, UVs or physics.
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("fp-contract=off")
#elif defined(_MSC_VER) && !defined(__clang__)
#pragma float_control(precise, on, push)
#if _MSC_VER >= 1930
#pragma fp_contract(off)
#endif
#endif
namespace sdk::perspective_span_detail {
// Before VS2022, float_control's stack did not preserve contraction state.
// Keep one common implementation there without leaking a pragma into callers.
#if defined(_MSC_VER) && !defined(__clang__) && _MSC_VER < 1930
__declspec(noinline)
#endif
inline void gradient_origin(int32_t &r, int32_t &g, int32_t &b,
    float r0, float g0, float b0,
    float dr_dx, float dg_dx, float db_dx,
    float dr_dy, float dg_dy, float db_dy, float px, float py) noexcept {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    r = static_cast<int32_t>((r0 + dr_dx * px + dr_dy * py) * (31.0f * 65536.0f));
    g = static_cast<int32_t>((g0 + dg_dx * px + dg_dy * py) * (63.0f * 65536.0f));
    b = static_cast<int32_t>((b0 + db_dx * px + db_dy * py) * (31.0f * 65536.0f));
}
}
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#elif defined(_MSC_VER) && !defined(__clang__)
#pragma float_control(pop)
#endif

namespace sdk::perspective_span_detail {
// Wrap before narrowing. Keeping the signed fraction separate preserves the
// texel immediately below zero, including negative subnormal coordinates.
inline int32_t fixed_coordinate(float coordinate, float period) noexcept {
    if (coordinate >= 0.0f && coordinate < period)
        return static_cast<int32_t>(coordinate * 65536.0f);
    // Periods are texture sizes, so powers of two. Integer steps give the same result as the library
    // calls below, which cost more than the chunk of pixels this runs for.
    if (coordinate >= -2147483648.0f && coordinate < 2147483648.0f) {
        const int32_t whole = static_cast<int32_t>(coordinate);
        const float fraction = (coordinate - static_cast<float>(whole)) * 65536.0f;
        int32_t part = static_cast<int32_t>(fraction);
        part -= static_cast<float>(part) > fraction;
        const int32_t texel = static_cast<int32_t>(static_cast<uint32_t>(whole) & (static_cast<uint32_t>(period) - 1u));
        return texel * 65536 + part;
    }
    const float integral = std::trunc(coordinate);
    float wrapped = std::fmod(integral, period);
    if (wrapped < 0.0f) wrapped += period;
    return static_cast<int32_t>(wrapped * 65536.0f) +
        static_cast<int32_t>(std::floor((coordinate - integral) * 65536.0f));
}
inline int32_t fixed_step(float step, float period) noexcept {
    const float half = period * 0.5f;
    if (step < -half || step > half) {
        step = std::fmod(step, period);
        if (step < -half) step += period;
        if (step > half) step -= period;
    }
    return static_cast<int32_t>(step * 65536.0f);
}
inline uint32_t nearest_texel(float value, uint32_t mask) noexcept {
    if (value >= -2147483648.0f && value < 2147483648.0f) {
        int32_t integral = static_cast<int32_t>(value);
        integral -= static_cast<float>(integral) > value;
        return static_cast<uint32_t>(integral) & mask;
    }
    float wrapped = std::fmod(std::floor(value), static_cast<float>(mask + 1u));
    if (wrapped < 0.0f) wrapped += static_cast<float>(mask + 1u);
    return static_cast<uint32_t>(wrapped);
}
}

namespace sdk::mapped_span_detail {
// Evaluate the original planes at absolute pixel centres, without accumulated
// UV/q stepping error. A constant attribute is preserved exactly: reconstructing
// c*q/q can lose its sign through underflow or cancellation even for finite q.
struct ExactPerspective {
    static constexpr bool fixed = false;
    float q_row, uq_row, vq_row;
    float dq_dx, duq_dx, dvq_dx;
    float x_origin;
    int x;
    uint32_t shift, mask_u, mask_v;
    bool constant_u, constant_v;
    float u, v;

    uint32_t at(int pixel) const noexcept {
        const float px = static_cast<float>(pixel) + 0.5f - x_origin;
        const float inv = constant_u && constant_v ? 0.0f : 1.0f / (q_row + px * dq_dx);
        const float sample_u = constant_u ? u : (uq_row + px * duq_dx) * inv;
        const float sample_v = constant_v ? v : (vq_row + px * dvq_dx) * inv;
        return (perspective_span_detail::nearest_texel(sample_v, mask_v) << shift) |
            perspective_span_detail::nearest_texel(sample_u, mask_u);
    }
    uint32_t one() const noexcept { return at(x); }
    void advance(unsigned count) noexcept { x += static_cast<int>(count); }
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
    uint32x4_t four() const noexcept {
        float32x4_t su, sv;
        project(x, su, sv);
        return in_range(span_bits(su, sv)) ? texels(su, sv) : singly(x);
    }
private:
    void project(int from, float32x4_t &su, float32x4_t &sv) const noexcept {
        alignas(16) static constexpr float centres[4] = {0.5f, 1.5f, 2.5f, 3.5f};
        const float32x4_t px = vaddq_f32(vdupq_n_f32(static_cast<float>(from) - x_origin), vld1q_f32(centres));
        const float32x4_t q = vmlaq_n_f32(vdupq_n_f32(q_row), px, dq_dx);
        // Two Newton-Raphson steps refine vrecpeq_f32 to full 24-bit IEEE float precision.
        float32x4_t inv = vrecpeq_f32(q);
        inv = vmulq_f32(vrecpsq_f32(q, inv), inv);
        inv = vmulq_f32(vrecpsq_f32(q, inv), inv);
        su = constant_u ? vdupq_n_f32(u) : vmulq_f32(vmlaq_n_f32(vdupq_n_f32(uq_row), px, duq_dx), inv);
        sv = constant_v ? vdupq_n_f32(v) : vmulq_f32(vmlaq_n_f32(vdupq_n_f32(vq_row), px, dvq_dx), inv);
    }
    // GCC turns NEON float comparisons into scalar ones unless fast-math is on, so these compare bits.
    // Magnitudes order the same way as integers, and infinity or NaN from a vanishing q is largest.
    static uint32x4_t span_bits(float32x4_t su, float32x4_t sv) noexcept {
        return vmaxq_u32(vreinterpretq_u32_f32(vabsq_f32(su)), vreinterpretq_u32_f32(vabsq_f32(sv)));
    }
    static bool in_range(uint32x4_t bits) noexcept {
        uint32x2_t largest = vmax_u32(vget_low_u32(bits), vget_high_u32(bits));
        largest = vpmax_u32(largest, largest);
        // The bits of 2147483520.0f, the largest float an int32_t can hold.
        return vget_lane_u32(largest, 0) < 0x4effffffu;
    }
    static uint32x4_t floors(float32x4_t value) noexcept {
        const int32x4_t whole = vcvtq_s32_f32(value);
        // Negative fractions round down: a positive difference, tested as an integer, yields -1.
        const float32x4_t over = vsubq_f32(vcvtq_f32_s32(whole), value);
        return vaddq_u32(vreinterpretq_u32_s32(whole), vcgtq_s32(vreinterpretq_s32_f32(over), vdupq_n_s32(0)));
    }
    uint32x4_t texels(float32x4_t su, float32x4_t sv) const noexcept {
        return vorrq_u32(vandq_u32(floors(su), vdupq_n_u32(mask_u)),
            vshlq_u32(vandq_u32(floors(sv), vdupq_n_u32(mask_v)), vdupq_n_s32(static_cast<int32_t>(shift))));
    }
    uint32x4_t singly(int from) const noexcept {
        const uint32_t values[4] = {at(from), at(from + 1), at(from + 2), at(from + 3)};
        return vld1q_u32(values);
    }
#endif
};
}
