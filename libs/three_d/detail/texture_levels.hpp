#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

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
    // Level-0 texel coordinates times `scale` are texel coordinates here, and so are texture
    // coordinates times `width` and `height`. These go below one where a long texture ran out of rows.
    float scale = 1, width = 0, height = 0;
};

// Levels including the texture itself.
inline int level_count(int width, int height, bool cutout) noexcept {
    int count = 1;
    while ((width > 1 || height > 1) && count < max_levels) {
        if (cutout && (std::min(width, height) / 2 < smallest_cutout)) break;
        width = std::max(width / 2, 1);
        height = std::max(height / 2, 1);
        ++count;
    }
    return count;
}

// Texels of every level after the first.
inline size_t extra_texels(int width, int height, int levels) noexcept {
    size_t total = 0;
    for (int level = 1; level < levels; ++level) {
        width = std::max(width / 2, 1);
        height = std::max(height / 2, 1);
        total += size_t(width) * size_t(height);
    }
    return total;
}

// Describes the levels of a texture whose smaller copies lie one after another in `extra`.
inline void describe(Level *levels, int count, const uint16_t *texels, const uint8_t *coverage,
                     const uint16_t *extra, const uint8_t *extra_coverage, int width, int height) noexcept {
    const float full_width = float(width), full_height = float(height);
    for (int i = 0; i < count; ++i) {
        const float scale = 1.0f / float(1u << i);
        uint32_t shift = 0;
        while ((1 << shift) < width) ++shift;
        levels[i] = {texels, coverage, shift, uint32_t(width - 1), uint32_t(height - 1), scale,
                     full_width * scale, full_height * scale};
        const size_t size = i ? size_t(width) * size_t(height) : 0;
        extra += size;
        if (extra_coverage) extra_coverage += size;
        texels = extra;
        coverage = extra_coverage;
        width = std::max(width / 2, 1);
        height = std::max(height / 2, 1);
    }
}

// Light is added, not pixel values: half black and half white looks like 188 of 255, not 128.
// A square is close to the sRGB curve and needs no table. All fields are fixed point, where one is
// 4096, and hold the average over a block of texels; the squares are already times their weight.
struct Mean {
    uint32_t r = 0, g = 0, b = 0, weight = 0, alpha = 0;
    void add(const Mean &other) noexcept {
        r += other.r; g += other.g; b += other.b; weight += other.weight; alpha += other.alpha;
    }
    void halve(int times) noexcept {
        const uint32_t half = (1u << times) >> 1;
        r = (r + half) >> times; g = (g + half) >> times; b = (b + half) >> times;
        weight = (weight + half) >> times; alpha = (alpha + half) >> times;
    }
};

class Builder {
public:
    // `levels` must describe writable storage; this is the one owner that fills it.
    Builder(const Level *levels, int count) noexcept : levels_(levels), count_(count) {}
    void build() noexcept {
        if (count_ < 2) return;
        const Level &last = levels_[count_ - 1];
        for (uint32_t y = 0; y <= last.mask_v; ++y)
            for (uint32_t x = 0; x <= last.mask_u; ++x) reduce(count_ - 1, x, y);
        if (levels_[0].coverage)
            for (int level = 1; level < count_; ++level) keep_coverage(level);
    }

private:
    // Visits level-0 texels in quadtree order, so that every level averages the original rather than
    // another rounded level, without scratch memory. Transparent texels count for next to nothing,
    // or the colour stored under a hole would darken its edge.
    Mean read(uint32_t x, uint32_t y) const noexcept {
        const Level &level = levels_[0];
        const size_t at = (size_t(y) << level.shift) | x;
        const uint32_t color = level.texels[at], r = color >> 11, g = (color >> 5) & 63u, b = color & 31u;
        const uint32_t alpha = level.coverage ? level.coverage[at] : 255u, weight = alpha >= 128 ? 4096u : 16u;
        return {r * r * weight, g * g * weight, b * b * weight, weight, alpha << 12};
    }
    // The rounded root of a quarter of `squares`, which add up four values whose sum is `sum`. The
    // plain average is never above it and seldom far below.
    static uint32_t root_of_four(uint32_t squares, uint32_t sum) noexcept {
        uint32_t root = (sum + 2) >> 2;
        while (squares >= (2 * root + 1) * (2 * root + 1)) ++root;
        return root;
    }
    // The same result as reading four texels one by one, for the blocks that make up nearly all of a
    // texture: all solid or all hidden. Animated textures pay for this on every update.
    bool reduce_block(uint32_t x, uint32_t y, Mean &mean) noexcept {
        const Level &level = levels_[1], &base = levels_[0];
        const size_t above = (size_t(y) << (base.shift + 1)) | (x << 1), below = above + (size_t(1) << base.shift);
        const size_t at = (size_t(y) << level.shift) | x;
        uint32_t weight = 4096, alpha = 4 * 255;
        if (const uint8_t *coverage = base.coverage) {
            const uint32_t a = coverage[above], b = coverage[above + 1], c = coverage[below], d = coverage[below + 1];
            if (((a & b & c & d) ^ (a | b | c | d)) & 128u) return false;
            if (a < 128) weight = 16;
            alpha = a + b + c + d;
            const_cast<uint8_t *>(level.coverage)[at] = uint8_t((alpha + 2) >> 2);
        }
        const uint32_t a = base.texels[above], b = base.texels[above + 1], c = base.texels[below], d = base.texels[below + 1];
        uint32_t color = a, red, green, blue;
        if (a == b && a == c && a == d) {
            const uint32_t r = a >> 11, g = (a >> 5) & 63u, v = a & 31u;
            red = 4 * r * r; green = 4 * g * g; blue = 4 * v * v;
        } else {
            const auto channel = [&](int shift, uint32_t mask, uint32_t &squares) {
                const uint32_t p = (a >> shift) & mask, q = (b >> shift) & mask, r = (c >> shift) & mask, s = (d >> shift) & mask;
                squares = p * p + q * q + r * r + s * s;
                return root_of_four(squares, p + q + r + s);
            };
            color = channel(11, 31, red) << 11;
            color |= channel(5, 63, green) << 5;
            color |= channel(0, 31, blue);
        }
        const_cast<uint16_t *>(level.texels)[at] = uint16_t(color);
        const uint32_t quarter = weight / 4;
        mean = {red * quarter, green * quarter, blue * quarter, weight, alpha << 10};
        return true;
    }
    Mean reduce(int index, uint32_t x, uint32_t y) noexcept {
        const Level &level = levels_[index], &finer = levels_[index - 1];
        const uint32_t wide = finer.mask_u > level.mask_u, tall = finer.mask_v > level.mask_v;
        Mean mean;
        if (index == 1 && wide && tall && reduce_block(x, y, mean)) return mean;
        for (uint32_t row = 0; row <= tall; ++row)
            for (uint32_t column = 0; column <= wide; ++column) {
                const uint32_t fx = (x << wide) + column, fy = (y << tall) + row;
                mean.add(index == 1 ? read(fx, fy) : reduce(index - 1, fx, fy));
            }
        mean.halve(int(wide + tall));
        const size_t at = (size_t(y) << level.shift) | x;
        const float scale = 1.0f / float(mean.weight);
        const auto root = [&](uint32_t square) { return uint32_t(std::sqrt(float(square) * scale) + 0.5f); };
        const_cast<uint16_t *>(level.texels)[at] = uint16_t((root(mean.r) << 11) | (root(mean.g) << 5) | root(mean.b));
        if (level.coverage) const_cast<uint8_t *>(level.coverage)[at] = uint8_t((mean.alpha + 2048) >> 12);
        return mean;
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
    int at(float depth, uint32_t dither = 0) const noexcept { return at_bits(bits_of(depth), dither); }
    int at_bits(int32_t depth, uint32_t dither = 0) const noexcept {
        const int level = int32_t(key + dither - 3u * uint32_t(depth)) >> 24;
        return level < 0 ? 0 : level > last ? last : level;
    }
};

// Measured with Blit3D.Mipmaps: a smaller offset crawls more, a larger one blurs what is near. Wider
// dithering hides the change better, but texels then flicker between levels as they cross rows.
constexpr float level_offset = 0.6f, level_dither = 0.25f;
// Rows alternate between both levels near a change, so that no line shows where it happens.
inline uint32_t row_dither(int row) noexcept {
    constexpr uint8_t order[4] = {0, 2, 1, 3};
    return order[row & 3] * uint32_t(level_dither * 16777216.0f / 4.0f);
}

}
