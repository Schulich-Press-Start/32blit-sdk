# Pip3D 498ceee4 patch: upstream has no occlusion rejection and draws chunks in storage order.
# When the Pip3D pin changes, re-derive every block below; each must match exactly once.
# Chunks draw nearest first and are skipped, before vertex work, when the coarse depth map shows
# they are covered. Triangles are tested again, before lighting and raster setup, only in chunks
# large enough on screen for part of them to be hidden; small chunks pay one test and one mark.
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/occlusion.hpp"
    "${blit3d_patched_include}/BlitOcclusion.hpp" COPYONLY)

function(blit3d_replace_once variable before after label)
    set(content "${${variable}}")
    string(FIND "${content}" "${before}" first)
    string(FIND "${content}" "${before}" last REVERSE)
    if(first EQUAL -1 OR NOT first EQUAL last)
        message(FATAL_ERROR "Blit3D overlay patch: ${label} must match exactly once")
    endif()
    string(REPLACE "${before}" "${after}" content "${content}")
    set(${variable} "${content}" PARENT_SCOPE)
endfunction()

function(blit3d_stage_occlusion)
    set(instance "${blit3d_patched_include}/Geometry/Instance.hpp")
    file(READ "${instance}" content)
    blit3d_replace_once(content [=[        uint16_t chunkIdx;
        uint8_t minBand;
        uint8_t maxBand;
    };]=] [=[        uint16_t chunkIdx;
        uint8_t minBand;
        uint8_t maxBand;
        // Inclusive frame bounds, nearest storable depth and eye distance of the chunk's box.
        int16_t minX, maxX, minY, maxY;
        uint16_t nearestDepth;
        float nearEyeZ;
    };]=] "chunk record")
    file(WRITE "${instance}" "${content}")

    set(pipeline "${blit3d_patched_include}/Rendering/Pipeline/Pipeline.cpp")
    file(READ "${pipeline}" content)
    blit3d_replace_once(content [=[#include <new>
#include <vector>
]=] [=[#include <algorithm>
#include <cstring>
#include <new>
#include <vector>

#include "BlitOcclusion.hpp"
]=] "includes")
    blit3d_replace_once(content [=[    PIP3D_HOT IRAM_ATTR static bool buildChunkBandCache(]=]
        [=[    using CoarseDepth = ::sdk::occlusion_detail::CoarseDepth<SCREEN_WIDTH, SCREEN_BAND_HEIGHT>;
    static BLIT3D_RENDER_LOCAL CoarseDepth g_coarseDepth;

    void Renderer::beginBandOcclusion() noexcept { g_coarseDepth.reset(); }
    void Renderer::raisedBandDepth(int top, int bottom) noexcept { g_coarseDepth.drew(0, top, SCREEN_WIDTH - 1, bottom - 1); }

    PIP3D_HOT IRAM_ATTR static bool buildChunkBandCache(]=] "coarse depth state")
    blit3d_replace_once(content [=[        const int32_t bandCountInt = static_cast<int32_t>(SCREEN_BAND_COUNT);
        const int32_t bandHeightInt = static_cast<int32_t>(SCREEN_BAND_HEIGHT);
]=] [=[        const int32_t bandCountInt = static_cast<int32_t>(SCREEN_BAND_COUNT);
        const int32_t bandHeightInt = static_cast<int32_t>(SCREEN_BAND_HEIGHT);
        // Rows of view-projection: a box's half extent along each clip axis is their absolute dot.
        const float clipX[3] = {fabsf(viewProjMatrix.m[0]) * viewportHalfWidth, fabsf(viewProjMatrix.m[4]) * viewportHalfWidth,
                                fabsf(viewProjMatrix.m[8]) * viewportHalfWidth};
        const float clipY[3] = {fabsf(viewProjMatrix.m[1]) * viewportHalfHeight, fabsf(viewProjMatrix.m[5]) * viewportHalfHeight,
                                fabsf(viewProjMatrix.m[9]) * viewportHalfHeight};
]=] "clip extents")
    blit3d_replace_once(content [=[            cache.records[cache.visibleCount++] = {
                static_cast<uint16_t>(i),
                minBand,
                maxBand};
        }

        return true;]=] [=[            ChunkBandRecord record{static_cast<uint16_t>(i), minBand, maxBand,
                0, static_cast<int16_t>(SCREEN_WIDTH - 1), 0, static_cast<int16_t>(SCREEN_HEIGHT - 1),
                ::sdk::occlusion_detail::unbounded, 0.0f};
            record.nearEyeZ = nearZ;
            if (nearZ > nearPlane)
            {
                const float farZ = chunkEyeZ + depthExtent;
                const float invNear = 1.0f / nearZ, invFar = 1.0f / farZ;
                // Bounds of centre*z +- extent over the box's whole depth range, padded one pixel.
                const auto bounds = [&](float centre, float half, float extent, int limit, int16_t &low, int16_t &high)
                {
                    const float middle = (centre - half) * chunkEyeZ;
                    const float from = middle - extent, to = middle + extent;
                    const float first = half + std::min(from * invNear, from * invFar) - 1.0f;
                    const float last = half + std::max(to * invNear, to * invFar) + 1.0f;
                    if (last < 0.0f || first >= static_cast<float>(limit))
                        return false;
                    low = static_cast<int16_t>(first <= 0.0f ? 0.0f : first);
                    high = static_cast<int16_t>(last >= static_cast<float>(limit - 1) ? limit - 1 : static_cast<int>(last));
                    return true;
                };
                if (!bounds(scr.x, viewportHalfWidth, clipX[0] * rX + clipX[1] * rY + clipX[2] * rZ,
                            SCREEN_WIDTH, record.minX, record.maxX) ||
                    !bounds(scr.y, viewportHalfHeight, clipY[0] * rX + clipY[1] * rY + clipY[2] * rZ,
                            SCREEN_HEIGHT, record.minY, record.maxY))
                    continue;
                record.minBand = static_cast<uint8_t>(record.minY / bandHeightInt);
                record.maxBand = static_cast<uint8_t>(record.maxY / bandHeightInt);
                record.nearestDepth = ::sdk::occlusion_detail::nearest_depth(g_wBufferScale * invFar, g_wBufferScale * invNear);
            }
            cache.records[cache.visibleCount++] = record;
        }

        // Nearest first fills the depth buffer before what it hides; equal chunks keep storage order.
        if (cache.visibleCount > 1)
            std::sort(cache.records, cache.records + cache.visibleCount, [](const ChunkBandRecord &a, const ChunkBandRecord &b)
                      { return a.nearEyeZ != b.nearEyeZ ? a.nearEyeZ < b.nearEyeZ : a.chunkIdx < b.chunkIdx; });
        return true;]=] "chunk record write")
    # The exact box bounds above replace the bounding-sphere estimate whenever the box is in front
    # of the near plane, so that estimate only runs for boxes crossing it.
    blit3d_replace_once(content [=[            if (chunkEyeZ > nearPlane)
            {
                const float chunkEyeZNear]=] [=[            const float depthExtent = fabsf(camFwd.x) * rX + fabsf(camFwd.y) * rY + fabsf(camFwd.z) * rZ;
            const float nearZ = chunkEyeZ - depthExtent;
            Vector3 scr;
            if (nearZ > nearPlane)
                scr = CameraController::project(worldCenter, viewProjMatrix, viewportHalfWidth, viewportHalfHeight, 0, 0);
            else if (chunkEyeZ > nearPlane)
            {
                const float chunkEyeZNear]=] "sphere estimate")
    blit3d_replace_once(content [=[            uint32_t &statsTotal;
            uint32_t &statsCulled;
        };]=] [=[            uint32_t &statsTotal;
            uint32_t &statsCulled;
            bool testTriangles = false;
        };]=] "face context")
    blit3d_replace_once(content [=[                if (maxX < 0.0f || minX >= ctx.viewportWidth)
                    return;
            }
]=] [=[                if (maxX < 0.0f || minX >= ctx.viewportWidth)
                    return;
                if (ctx.testTriangles)
                {
                    const float nearZ = (p0.z > p1.z) ? ((p0.z > p2.z) ? p0.z : p2.z) : ((p1.z > p2.z) ? p1.z : p2.z);
                    const float farZ = (p0.z < p1.z) ? ((p0.z < p2.z) ? p0.z : p2.z) : ((p1.z < p2.z) ? p1.z : p2.z);
                    const auto pixel = [](float value, float limit)
                    { return static_cast<int>(value <= 0.0f ? 0.0f : (value >= limit ? limit : value)); };
                    const int left = pixel(minX - 1.0f, ctx.viewportWidth), right = pixel(maxX + 1.0f, ctx.viewportWidth);
                    const int top = pixel(minY - 1.0f - ctx.bandTopF, SCREEN_BAND_HEIGHT);
                    const int bottom = pixel(maxY + 1.0f - ctx.bandTopF, SCREEN_BAND_HEIGHT);
                    if (g_coarseDepth.triangle_hidden(left, top, right, bottom,
                            ::sdk::occlusion_detail::nearest_depth(farZ, nearZ), ctx.zBuffer->data()))
                        return;
                    g_coarseDepth.drew(left, top, right, bottom);
                }
            }
            else if (ctx.testTriangles)
                g_coarseDepth.drew(0, 0, SCREEN_WIDTH - 1, SCREEN_BAND_HEIGHT - 1);
]=] "triangle rejection")
    blit3d_replace_once(content [=[                if (bandIndex < rec.minBand || bandIndex > rec.maxBand)
                    continue;
]=] [=[                if (bandIndex < rec.minBand || bandIndex > rec.maxBand)
                    continue;
                if (g_coarseDepth.hidden(rec.minX, rec.minY - bandTop, rec.maxX, rec.maxY - bandTop,
                                         rec.nearestDepth, zBuffer.data()))
                    continue;
                {
                    const int top = std::max<int>(rec.minY, bandTop), bottom = std::min<int>(rec.maxY, bandBottom - 1);
                    ctx.testTriangles = (rec.maxX - rec.minX) * (bottom - top) >= 64 * 48;
                    if (!ctx.testTriangles)
                        g_coarseDepth.drew(rec.minX, top - bandTop, rec.maxX, bottom - bandTop);
                }
]=] "chunk rejection")
    file(WRITE "${pipeline}" "${content}")

    set(renderer "${blit3d_patched_include}/Rendering/Renderer.hpp")
    file(READ "${renderer}" content)
    blit3d_replace_once(content [=[        void drawBandInstances(int bandIndex, const BandCullItem *items, size_t count);]=]
        [=[        void drawBandInstances(int bandIndex, const BandCullItem *items, size_t count);
        // Forget the previous band's coarse depth. Call once per band, after its depth is cleared.
        void beginBandOcclusion() noexcept;
        // The depth of these rows of the band was made nearer from outside.
        void raisedBandDepth(int top, int bottom) noexcept;]=] "band occlusion declaration")
    file(WRITE "${renderer}" "${content}")
endfunction()
blit3d_stage_occlusion()
