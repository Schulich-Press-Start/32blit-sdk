#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#include <arm_neon.h>
#define BLIT3D_LEVELS_NEON 1
#else
#define BLIT3D_LEVELS_NEON 0
#endif

// Smaller copies of a texture, and the choice between them while drawing. One nearest sample per
// pixel cannot represent a surface that shows several texels in each pixel: which texels it hits
// changes with every camera movement, which reads as crawling grain.
namespace sdk::texture_level_detail {

// A 2048-texel side halves eleven times.
constexpr int max_levels = 12;
// Below this size a cutout has too few texels to keep its shape.
constexpr int smallest_cutout = 8;

// One copy, ready to sample. Level 0 is the texture itself.
struct Level {
    const uint16_t *texels = nullptr;
    const uint8_t *coverage = nullptr;
    uint32_t shift = 0, mask_u = 0, mask_v = 0;
    float width = 0, height = 0;
};

// Levels including the texture itself. They end when the shorter side is one texel, so strips of
// separate colours stay exact.
inline int level_count(int width, int height, bool cutout) noexcept {
    int count = 1;
    while (width > 1 && height > 1 && count < max_levels) {
        if (cutout && (std::min(width, height) / 2 < smallest_cutout)) break;
        width /= 2;
        height /= 2;
        ++count;
    }
    return count;
}

// Texels of every level after the first.
inline size_t extra_texels(int width, int height, int levels) noexcept {
    size_t total = 0;
    for (int level = 1; level < levels; ++level) {
        width /= 2;
        height /= 2;
        total += size_t(width) * size_t(height);
    }
    return total;
}

// Describes the levels of a texture whose smaller copies lie one after another in `extra`.
inline void describe(Level *levels, int count, const uint16_t *texels, const uint8_t *coverage,
                     const uint16_t *extra, const uint8_t *extra_coverage, int width, int height) noexcept {
    for (int i = 0; i < count; ++i) {
        uint32_t shift = 0;
        while ((1 << shift) < width) ++shift;
        levels[i] = {texels, coverage, shift, uint32_t(width - 1), uint32_t(height - 1), float(width), float(height)};
        const size_t size = i ? size_t(width) * size_t(height) : 0;
        extra += size;
        if (extra_coverage) extra_coverage += size;
        texels = extra;
        coverage = extra_coverage;
        width /= 2;
        height /= 2;
    }
}

// Fills the smaller levels, each from the one before it. Light is added, not pixel values: half
// black and half white looks like 188 of 255, not 128. A square is close to the sRGB curve and
// needs no table. Animated textures are rebuilt on every update, so opaque rows use NEON; both
// forms round exactly and agree.
class Builder {
public:
    // `levels` must describe writable storage; this is the one owner that fills it.
    Builder(const Level *levels, int count) noexcept : levels_(levels), count_(count) {}
    void build() noexcept {
        for (int level = 1; level < count_; ++level) halve(levels_[level - 1], levels_[level]);
        if (levels_[0].coverage)
            for (int level = 1; level < count_; ++level) keep_coverage(level);
    }

private:
    // The rounded root of a quarter of `squares`, which add up four values whose sum is `sum`. The
    // plain average is never above it.
    static uint32_t root_of_four(uint32_t squares, uint32_t sum) noexcept {
        uint32_t root = (sum + 2) >> 2;
        while (squares >= (2 * root + 1) * (2 * root + 1)) ++root;
        return root;
    }
    static uint16_t average(uint32_t a, uint32_t b, uint32_t c, uint32_t d) noexcept {
        const auto channel = [&](int shift, uint32_t mask) {
            const uint32_t p = (a >> shift) & mask, q = (b >> shift) & mask, r = (c >> shift) & mask, s = (d >> shift) & mask;
            return root_of_four(p * p + q * q + r * r + s * s, p + q + r + s);
        };
        return uint16_t((channel(11, 31) << 11) | (channel(5, 63) << 5) | channel(0, 31));
    }
    // Hidden texels count for next to nothing, or the colour stored under a hole would darken its edge.
    static uint16_t average(const uint32_t (&color)[4], const uint32_t (&alpha)[4]) noexcept {
        const float scale = 1.0f / float(alpha[0] + alpha[1] + alpha[2] + alpha[3] + 4);
        const auto channel = [&](int shift, uint32_t mask) {
            uint32_t squares = 0;
            for (int i = 0; i < 4; ++i) {
                const uint32_t value = (color[i] >> shift) & mask;
                squares += value * value * (alpha[i] + 1);
            }
            return uint32_t(std::sqrt(float(squares) * scale) + 0.5f);
        };
        return uint16_t((channel(11, 31) << 11) | (channel(5, 63) << 5) | channel(0, 31));
    }
#if BLIT3D_LEVELS_NEON
    // Eight results of one channel. The estimated root is at most one off, which two exact
    // comparisons repair.
    static uint16x8_t average(uint16x8_t a, uint16x8_t b, uint16x8_t c, uint16x8_t d) noexcept {
        const uint16x8_t left = vmlaq_u16(vmulq_u16(a, a), c, c), right = vmlaq_u16(vmulq_u16(b, b), d, d);
        const uint16x8_t squares = vcombine_u16(vpadd_u16(vget_low_u16(left), vget_high_u16(left)),
                                                vpadd_u16(vget_low_u16(right), vget_high_u16(right)));
        const auto half_root = [](uint16x4_t value) {
            const float32x4_t f = vcvtq_f32_u32(vmovl_u16(value));
            return vmovn_u32(vcvtq_u32_f32(vmlaq_n_f32(vdupq_n_f32(0.5f), vmulq_f32(f, vrsqrteq_f32(f)), 0.5f)));
        };
        uint16x8_t root = vcombine_u16(half_root(vget_low_u16(squares)), half_root(vget_high_u16(squares)));
        const uint16x8_t one = vdupq_n_u16(1), twice = vaddq_u16(root, root);
        const uint16x8_t above = vaddq_u16(twice, one), below = vqsubq_u16(twice, one);
        root = vsubq_u16(root, vcgeq_u16(squares, vmulq_u16(above, above)));
        return vaddq_u16(root, vcltq_u16(squares, vmulq_u16(below, below)));
    }
    static void average_row(const uint16_t *top, const uint16_t *bottom, uint16_t *out, uint32_t count) noexcept {
        for (; count; count -= 8, top += 16, bottom += 16, out += 8) {
            const uint16x8_t a = vld1q_u16(top), b = vld1q_u16(top + 8), c = vld1q_u16(bottom), d = vld1q_u16(bottom + 8);
            const uint16x8_t green = vdupq_n_u16(63), blue = vdupq_n_u16(31);
            const uint16x8_t r = average(vshrq_n_u16(a, 11), vshrq_n_u16(b, 11), vshrq_n_u16(c, 11), vshrq_n_u16(d, 11));
            const uint16x8_t g = average(vandq_u16(vshrq_n_u16(a, 5), green), vandq_u16(vshrq_n_u16(b, 5), green),
                                         vandq_u16(vshrq_n_u16(c, 5), green), vandq_u16(vshrq_n_u16(d, 5), green));
            const uint16x8_t v = average(vandq_u16(a, blue), vandq_u16(b, blue), vandq_u16(c, blue), vandq_u16(d, blue));
            vst1q_u16(out, vsliq_n_u16(vsliq_n_u16(v, g, 5), r, 11));
        }
    }
#endif
    static void halve(const Level &from, const Level &to) noexcept {
        const uint32_t width = to.mask_u + 1;
        for (uint32_t y = 0; y <= to.mask_v; ++y) {
            const uint16_t *top = from.texels + (size_t(2 * y) << from.shift), *bottom = top + (size_t(1) << from.shift);
            auto *out = const_cast<uint16_t *>(to.texels) + (size_t(y) << to.shift);
            if (!from.coverage) {
#if BLIT3D_LEVELS_NEON
                if (width >= 8) {
                    average_row(top, bottom, out, width);
                    continue;
                }
#endif
                for (uint32_t x = 0; x < width; ++x) out[x] = average(top[2 * x], top[2 * x + 1], bottom[2 * x], bottom[2 * x + 1]);
                continue;
            }
            const uint8_t *alpha_top = from.coverage + (top - from.texels), *alpha_bottom = alpha_top + (size_t(1) << from.shift);
            auto *alpha_out = const_cast<uint8_t *>(to.coverage) + (size_t(y) << to.shift);
            for (uint32_t x = 0; x < width; ++x) {
                const uint32_t color[4] = {top[2 * x], top[2 * x + 1], bottom[2 * x], bottom[2 * x + 1]};
                const uint32_t alpha[4] = {alpha_top[2 * x], alpha_top[2 * x + 1], alpha_bottom[2 * x], alpha_bottom[2 * x + 1]};
                const bool even = alpha[0] == alpha[1] && alpha[0] == alpha[2] && alpha[0] == alpha[3];
                out[x] = even ? average(color[0], color[1], color[2], color[3]) : average(color, alpha);
                alpha_out[x] = uint8_t((alpha[0] + alpha[1] + alpha[2] + alpha[3] + 2) >> 2);
            }
        }
    }

    // Averaged coverage crosses the cutoff of 128 in the wrong number of texels: thin bars vanish
    // and small holes close. Keep the original's solid share instead, most covered texels first.
    // Hard edges give many texels equal coverage, so an even pattern over positions breaks ties.
    void keep_coverage(int index) noexcept {
        const Level &base = levels_[0], &level = levels_[index];
        const size_t base_size = (size_t(base.mask_v) + 1) << base.shift, size = (size_t(level.mask_v) + 1) << level.shift;
        size_t solid = 0;
        for (size_t i = 0; i < base_size; ++i) solid += base.coverage[i] >= 128;
        const auto rank = [&](size_t at) {
            constexpr uint8_t pattern[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
            return uint32_t(level.coverage[at] >> 2) * 16u + pattern[((at >> level.shift) & 3u) * 4u + (at & level.mask_u & 3u)];
        };
        uint32_t histogram[1024] = {};
        for (size_t i = 0; i < size; ++i) ++histogram[rank(i)];
        const size_t wanted = (solid * size + base_size / 2) / base_size;
        uint32_t lowest = 1024;
        for (size_t kept = 0; lowest > 0 && kept < wanted;) kept += histogram[--lowest];
        auto *coverage = const_cast<uint8_t *>(level.coverage);
        for (size_t i = 0; i < size; ++i) coverage[i] = rank(i) >= lowest ? 255 : 0;
    }

    const Level *levels_;
    int count_;
};

inline int32_t bits_of(float value) noexcept {
    int32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

// Which level a triangle samples. The texel area under a pixel of a plane in perspective is a
// constant of the triangle divided by the cube of its depth value, so depth alone decides, without
// a divide or any UV derivative. Float bits are close enough to a base-two logarithm: the result is
// at most an eighth of a level off, and equal depths on one plane always agree.
struct Choice {
    // Level = (area - 3 * depth) in logarithms, in units of 2^-24 levels.
    uint32_t key = 0;
    int last = 0;

    // `area` is texels per pixel times depth cubed; `offset` shifts the result by parts of a level.
    Choice() = default;
    Choice(float area, int levels, float offset) noexcept
        : key(uint32_t(bits_of(area)) + (254u << 23) + uint32_t(int32_t(offset * 16777216.0f))), last(levels - 1) {}
    int at_bits(int32_t depth, uint32_t dither = 0) const noexcept {
        const int level = int32_t(key + dither - 3u * uint32_t(depth)) >> 24;
        return level < 0 ? 0 : level > last ? last : level;
    }
    // The greatest depth value, hence the nearest point, that still samples `level` or a smaller copy.
    float nearest_depth(int level, uint32_t dither) const noexcept {
        const uint32_t bits = (key + dither - (uint32_t(level) << 24)) / 3u;
        float depth;
        std::memcpy(&depth, &bits, sizeof(depth));
        return depth;
    }
};

// Measured with Blit3D.Mipmaps: a smaller offset crawls more, a larger one blurs what is near. Wider
// dithering hides the change better, but texels then flicker between levels as they cross rows.
constexpr float level_offset = 0.6f, level_dither = 0.25f;
// The level of a surface that shows `size` texels per pixel everywhere, given as float bits. Below
// `first_smaller` that is level 0.
constexpr int32_t first_smaller = (127 << 23) + (1 << 24) - int32_t(level_offset * 16777216.0f);
inline int whole_level(int32_t size, int levels) noexcept {
    return std::min(int((size - first_smaller + (1 << 24)) >> 24), levels - 1);
}
// Rows alternate between both levels near a change, so that no line shows where it happens.
inline uint32_t row_dither(int row) noexcept {
    constexpr uint8_t order[4] = {0, 2, 1, 3};
    return order[row & 3] * uint32_t(level_dither * 16777216.0f / 4.0f);
}


// Twice the pixels of the smallest triangle that may be split between levels. On smaller ones a
// level that changes at the edge instead of inside does not show, and setting up twice would cost
// more than their pixels.
constexpr float smallest_split = 128.0f;

// Depth values over the screen, through a corner at x, y and depth.
struct DepthPlane {
    float x, y, depth, dx, dy;
};

// The pixels of a triangle that sample one level: a depth range, hence one run in every row.
struct Part {
    const Level *level;
    DepthPlane plane;
    float pixels_per_depth;
    // Depth limits of each dithered row. A pixel belongs to the part above `low`, up to `high`.
    float low[4], high[4];

    // Neighbouring levels compute the pixel of their shared limit alike, so parts neither overlap
    // nor leave a gap.
    void clip(int y, int screen_y, int16_t &first, int16_t &last) const noexcept {
        const float depth = plane.depth + (float(y) + 0.5f - plane.y) * plane.dy;
        const auto pixel_at = [&](float limit) {
            const float x = plane.x - 0.5f + (limit - depth) * pixels_per_depth;
            // Rounds down: the value is not negative once one is added.
            return int(std::min(std::max(x + 1.0f, 0.0f), 32767.0f)) - 1;
        };
        int before = pixel_at(low[screen_y & 3]), end = pixel_at(high[screen_y & 3]);
        if (pixels_per_depth < 0) std::swap(before, end);
        first = int16_t(std::max(int(first), before + 1));
        last = int16_t(std::min(int(last), end));
    }
};

inline Part part_of(const Choice &choice, const Level *levels, int index, int nearest, int farthest,
                    const DepthPlane &plane) noexcept {
    // A row of constant depth has no slope to divide by; any steep one puts it on one side.
    constexpr float steepest = 1e30f;
    Part part{levels + index, plane, std::fabs(plane.dx) > 1.0f / steepest ? 1.0f / plane.dx : steepest, {}, {}};
    for (int row = 0; row < 4; ++row) {
        part.low[row] = index < farthest ? choice.nearest_depth(index + 1, row_dither(row)) : -steepest;
        part.high[row] = index > nearest ? choice.nearest_depth(index, row_dither(row)) : steepest;
    }
    return part;
}

}

#undef BLIT3D_LEVELS_NEON
