#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>

#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
#include <arm_neon.h>
#endif

namespace sdk::occlusion_detail {

constexpr uint16_t depth_mask = 0x7fff;
// Never hidden: nearer than any stored depth.
constexpr uint16_t unbounded = 0xffff;

// Nearest depth any pixel of a primitive can store, given its depth range. Larger is nearer.
// The rasterizer steps depth in fixed point from one vertex and may place a span end a fraction
// of a pixel outside a steep edge, so the bound grows with the slope as well as the rounding.
inline uint16_t nearest_depth(float low, float high) noexcept {
    const float bound = high + (high - low) * (1.0f / 64.0f) + 2.0f;
    return bound >= float(depth_mask) ? depth_mask : static_cast<uint16_t>(bound);
}

// Farthest stored depth of each 16x8 cell of one render band. Drawing only moves depth nearer, so a
// stale cell still answers "hidden" correctly; it is read again only when that could change a "visible".
template<int Width, int Height>
class CoarseDepth {
public:
    static constexpr int cell_width = 16, cell_height = 8;
    static constexpr int columns = (Width + cell_width - 1) / cell_width;
    static constexpr int rows = (Height + cell_height - 1) / cell_height;
    static_assert(columns <= 64 && Width % cell_width == 0);

    void reset() noexcept {
        std::memset(farthest_, 0, sizeof(farthest_));
        std::memset(changed_, 0, sizeof(changed_));
        misses_ = skip_ = 0;
    }

    // Inclusive pixel bounds in band coordinates; true when no pixel inside can pass the depth test.
    bool hidden(int x0, int y0, int x1, int y1, uint16_t nearest, const uint16_t *depth) noexcept {
        if (nearest == unbounded || !clamp(x0, y0, x1, y1)) return false;
        for (int row = y0; row <= y1; ++row)
            for (int column = x0; column <= x1; ++column) {
                if (farthest_[row][column] >= nearest) continue;
                const uint64_t bit = uint64_t(1) << column;
                if (!(changed_[row] & bit)) return false;
                changed_[row] &= ~bit;
                if ((farthest_[row][column] = scan(depth, row, column)) < nearest) return false;
            }
        return true;
    }

    // Triangle form: stops asking for a while when nothing nearby turns out to be hidden.
    bool triangle_hidden(int x0, int y0, int x1, int y1, uint16_t nearest, const uint16_t *depth) noexcept {
        if (skip_) { --skip_; return false; }
        if (hidden(x0, y0, x1, y1, nearest, depth)) { misses_ = 0; return true; }
        if (++misses_ == 32) { misses_ = 0; skip_ = 96; }
        return false;
    }

    void drew(int x0, int y0, int x1, int y1) noexcept {
        if (!clamp(x0, y0, x1, y1)) return;
        const uint64_t bits = (~uint64_t(0) >> (63 - (x1 - x0))) << x0;
        for (int row = y0; row <= y1; ++row) changed_[row] |= bits;
    }

private:
    static bool clamp(int &x0, int &y0, int &x1, int &y1) noexcept {
        x0 = std::max(x0, 0) / cell_width;
        y0 = std::max(y0, 0) / cell_height;
        if (x1 < 0 || y1 < 0) return false;
        x1 = std::min(x1, Width - 1) / cell_width;
        y1 = std::min(y1, Height - 1) / cell_height;
        return x0 <= x1 && y0 <= y1;
    }

    static uint16_t scan(const uint16_t *depth, int row, int column) noexcept {
        const int first = row * cell_height, last = std::min(first + cell_height, Height);
        depth += size_t(first) * Width + size_t(column) * cell_width;
#if (defined(__ARM_NEON) || defined(__ARM_NEON__)) && !defined(BLIT3D_SCALAR_SPANS)
        const uint16x8_t mask = vdupq_n_u16(depth_mask);
        uint16x8_t low = mask;
        for (int y = first; y < last; ++y, depth += Width)
            low = vminq_u16(low, vminq_u16(vandq_u16(vld1q_u16(depth), mask), vandq_u16(vld1q_u16(depth + 8), mask)));
        uint16x4_t half = vmin_u16(vget_low_u16(low), vget_high_u16(low));
        half = vpmin_u16(half, half);
        half = vpmin_u16(half, half);
        return vget_lane_u16(half, 0);
#else
        uint16_t low = depth_mask;
        for (int y = first; y < last; ++y, depth += Width)
            for (int x = 0; x < cell_width; ++x) low = std::min<uint16_t>(low, depth[x] & depth_mask);
        return low;
#endif
    }

    uint16_t farthest_[rows][columns];
    uint64_t changed_[rows];
    uint16_t misses_, skip_;
};

}
