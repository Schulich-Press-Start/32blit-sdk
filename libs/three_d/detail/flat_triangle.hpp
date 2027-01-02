#pragma once

// Included by Pip3D's MeshDraw.hpp as BlitFlatTriangle.hpp, after its rasterizers.
#include "BlitFlatCamera.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#if defined(__ELF__)
#define BLIT3D_FLAT_CODE __attribute__((noinline, section(".text_flat")))
#else
#define BLIT3D_FLAT_CODE PIP3D_NOINLINE
#endif

namespace pip3D
{
    // The current view's depth for what places single points; off for a perspective camera.
    inline BLIT3D_RENDER_LOCAL ::sdk::flat_detail::Depth g_flatDepth;
}

namespace pip3D::Rasterizer
{
    // Rasterizer::fillTriangle() for a flat camera: the same pixels, but it starts every row at its own depth.
    // Counting from the left side of the screen overflows on walls seen almost from their edge, whose depth is
    // steeper here than near a lens, and corners of a large floor can lie further away than 16.16 reaches.
    BLIT3D_FLAT_CODE static bool fillTriangleFlat(const Vector3 &p0, const Vector3 &p1, const Vector3 &p2, float bandTop,
                                                  uint16_t color, uint16_t *pixels, uint16_t *depth, int width, int height) noexcept
    {
        const Vector3 *a = &p0, *b = &p1, *c = &p2;
        if (a->y > b->y) std::swap(a, b);
        if (b->y > c->y) std::swap(b, c);
        if (a->y > b->y) std::swap(a, b);

        const float acx = a->x - c->x, acy = a->y - c->y, bcx = b->x - c->x, bcy = b->y - c->y;
        const float det = acx * bcy - acy * bcx;
        if (det > -1e-6f && det < 1e-6f)
            return false;
        const float acz = a->z - c->z, bcz = b->z - c->z, inverse = 1.0f / det;
        const float depthX = (acz * bcy - acy * bcz) * inverse, depthY = (acx * bcz - acz * bcx) * inverse;
        // Steeper than the whole range within a pixel: the span is one pixel long, and its step means nothing.
        const int32_t step = static_cast<int32_t>(std::clamp(depthX, -32767.0f, 32767.0f) * kZDepthScale);

        // The first pixel whose middle is at or behind a place.
        const auto first = [](float place, int limit)
        { return static_cast<int>(ceilf(std::clamp(place - 0.5f, 0.0f, static_cast<float>(limit)))); };
        const float topY = a->y - bandTop, middleY = b->y - bandTop, bottomY = c->y - bandTop;
        const int middle = first(middleY, height), bottom = first(bottomY, height);
        // Without a height the edge has no row either.
        const auto slope = [](const Vector3 &from, const Vector3 &to)
        { return to.y > from.y ? (to.x - from.x) / (to.y - from.y) : 0.0f; };
        const float longSlope = slope(*a, *c), upperSlope = slope(*a, *b), lowerSlope = slope(*b, *c);
        for (int y = first(topY, height); y < bottom; ++y)
        {
            const float row = static_cast<float>(y) + 0.5f;
            const float along = a->x + longSlope * (row - topY);
            const float across = y < middle ? a->x + upperSlope * (row - topY) : b->x + lowerSlope * (row - middleY);
            const int from = first(std::min(along, across), width), to = first(std::max(along, across), width);
            if (from >= to)
                continue;
            const float start = c->z + depthY * (row - bottomY) + depthX * (static_cast<float>(from) + 0.5f - c->x);
            const size_t at = static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(from);
            detail::fillScanlinePlain(depth + at, pixels + at, static_cast<uint32_t>(to - from),
                                      static_cast<int32_t>(std::clamp(start, 0.0f, 32767.0f) * kZDepthScale), step, color);
        }
        return true;
    }
}
