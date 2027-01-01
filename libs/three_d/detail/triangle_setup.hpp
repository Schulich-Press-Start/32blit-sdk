#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "BlitRasterMath.hpp"

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#include <arm_neon.h>
#define BLIT3D_SETUP_NEON 1
#else
#define BLIT3D_SETUP_NEON 0
#endif

// The work a textured triangle needs before its first row. A VFP comparison costs a Cortex-A7 a
// stall for its flags, so these helpers compare float bits in integer registers, or keep the whole
// decision in NEON and transfer the answer once. Every result equals the plain float expression.
namespace sdk::triangle_setup_detail {

// One corner. y is relative to the render band and w is the eye distance; light is 0 to 1.
struct Corner {
    float x, y, z, w;
    float r, g, b;
    float u, v;
};

inline int32_t float_bits(float value) noexcept {
    int32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

// Orders finite floats as integers, with both zeros equal.
inline int32_t order(float value) noexcept {
    const int32_t bits = float_bits(value);
    return bits < 0 ? static_cast<int32_t>(0x80000000u - static_cast<uint32_t>(bits)) : bits;
}

inline void sort_by_y(const Corner *&a, const Corner *&b, const Corner *&c) noexcept {
    int32_t ya = order(a->y), yb = order(b->y), yc = order(c->y);
    if (ya > yb) { std::swap(a, b); std::swap(ya, yb); }
    if (yb > yc) { std::swap(b, c); std::swap(yb, yc); }
    if (ya > yb) std::swap(a, b);
}

// Rows whose centres lie in the upper half [top, middle) and lower half [middle, bottom).
struct Rows {
    int top, middle, bottom;
};
inline Rows covered_rows(const Corner &a, const Corner &b, const Corner &c, int height) noexcept {
#if BLIT3D_SETUP_NEON
    const float32x4_t y = vcombine_f32(vld1_lane_f32(&b.y, vld1_dup_f32(&a.y), 1), vld1_dup_f32(&c.y));
    const float32x4_t clipped = vmaxq_f32(vminq_f32(vsubq_f32(y, vdupq_n_f32(0.5f)),
        vdupq_n_f32(static_cast<float>(height))), vdupq_n_f32(0.0f));
    const int32x4_t truncated = vcvtq_s32_f32(clipped);
    const int32x4_t error = vreinterpretq_s32_f32(vsubq_f32(clipped, vcvtq_f32_s32(truncated)));
    const uint16x4_t rows = vmovn_u32(vreinterpretq_u32_s32(
        vsubq_s32(truncated, vreinterpretq_s32_u32(vcgtq_s32(error, vdupq_n_s32(0))))));
    const uint64_t all = vget_lane_u64(vreinterpret_u64_u16(rows), 0);
    const uint32_t upper = static_cast<uint32_t>(all);
    return {static_cast<int>(upper & 0xffffu), static_cast<int>(upper >> 16),
            static_cast<int>(static_cast<uint32_t>(all >> 32) & 0xffffu)};
#else
    using raster_detail::clipped_ceil;
    return {clipped_ceil(a.y - 0.5f, height), clipped_ceil(b.y - 0.5f, height), clipped_ceil(c.y - 0.5f, height)};
#endif
}

// Three equal floats. Zeros of different sign count as different, which only skips a shortcut.
inline bool all_equal(const float &a, const float &b, const float &c) noexcept {
    const int32_t bits = float_bits(a);
    return bits == float_bits(b) && bits == float_bits(c);
}

// std::trunc without the library call. Values of 2^23 and more have no fraction.
inline float whole(const float &value) noexcept {
    return (float_bits(value) & 0x7fffffff) < 0x4b000000 ? static_cast<float>(static_cast<int32_t>(value)) : value;
}

// True when light differs by less than 0.001 between neighbouring corners in every channel.
inline bool same_light(const Corner &a, const Corner &b, const Corner &c) noexcept {
#if BLIT3D_SETUP_NEON
    // The fourth lane reads u, which follows b, and is ignored.
    const float32x4_t middle = vld1q_f32(&b.r);
    const float32x4_t apart = vmaxq_f32(vabdq_f32(vld1q_f32(&a.r), middle), vabdq_f32(middle, vld1q_f32(&c.r)));
    const float32x2_t most = vmax_f32(vget_low_f32(apart), vdup_lane_f32(vget_high_f32(apart), 0));
    return vget_lane_s32(vreinterpret_s32_f32(vpmax_f32(most, most)), 0) < float_bits(1e-3f);
#else
    const auto near = [](float p, float q) { return std::fabs(p - q) < 1e-3f; };
    return near(a.r, b.r) && near(b.r, c.r) && near(a.g, b.g) && near(b.g, c.g) && near(a.b, b.b) && near(b.b, c.b);
#endif
}

// RGB565 channel multipliers for one light colour, where full light is exactly 32, 64 and 32.
struct Weights {
    uint32_t r, g, b;
};
inline Weights light_weights(const Corner &corner) noexcept {
#if BLIT3D_SETUP_NEON
    alignas(16) static constexpr float maximum[4] = {31.0f, 63.0f, 31.0f, 0.0f};
    alignas(16) static constexpr int32_t shift[4] = {-4, -5, -4, 0};
    const float32x4_t light = vmaxq_f32(vminq_f32(vld1q_f32(&corner.r), vdupq_n_f32(1.0f)), vdupq_n_f32(0.0f));
    const uint32x4_t level = vcvtq_u32_f32(vaddq_f32(vmulq_f32(light, vld1q_f32(maximum)), vdupq_n_f32(0.5f)));
    alignas(16) uint32_t weights[4];
    vst1q_u32(weights, vaddq_u32(level, vshlq_u32(level, vld1q_s32(shift))));
    return {weights[0], weights[1], weights[2]};
#else
    const auto level = [](float light, float maximum) {
        return static_cast<uint32_t>(std::clamp(light, 0.0f, 1.0f) * maximum + 0.5f);
    };
    const uint32_t r = level(corner.r, 31.0f), g = level(corner.g, 63.0f), b = level(corner.b, 31.0f);
    return {r + (r >> 4), g + (g >> 5), b + (b >> 4)};
#endif
}

}

#undef BLIT3D_SETUP_NEON
