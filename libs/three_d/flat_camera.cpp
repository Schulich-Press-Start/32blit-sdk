// Draws mesh instances for a flat camera. Pip3D's loop over a mesh's chunks finds its visible chunks and
// projected vertices in caches, and fills in what is missing for a perspective camera. Here they are filled
// for a flat one first, so that loop needs no change and perspective pays nothing.
#include "Rendering/Renderer.hpp"
#include "Rendering/Pipeline/Culling.hpp"
#include "BlitOcclusion.hpp"

#include <algorithm>
#include <cmath>

namespace pip3D
{
    namespace
    {
        // ChunkBandRecord::nearEyeZ of a chunk that lies on both sides of the range between the planes.
        constexpr float reachesThrough = -1.0f;

        // The visible chunks, nearest first, as buildChunkBandCache() leaves them for a perspective camera.
        bool findFlatChunks(const Renderer &renderer, const Camera &camera, MeshInstance &instance, ChunkBandCache &cache) noexcept
        {
            const Mesh &mesh = *instance.getMesh();
            const uint32_t count = mesh.numChunks();
            cache.reset(g_frameStamp);
            cache.instanceVersion = instance.version();
            if (!cache.ensure(static_cast<uint16_t>(count)))
                return false;

            const Matrix4x4 &toWorld = instance.transform(), &toClip = renderer.getViewProjMatrix();
            const float halfWidth = static_cast<float>(SCREEN_WIDTH) * 0.5f, halfHeight = static_cast<float>(SCREEN_HEIGHT) * 0.5f;
            const auto &depth = camera.flatDepth;
            const Vector3 forward = camera.forward();
            const bool cullBack = instance.backfaceCullEnabled(renderer.getBackfaceCullingEnabled());
            const float scale = mesh.getQScale();
            // Half the size of a box along a direction.
            const auto reach = [](float x, float y, float z, const Vector3 &half)
            { return fabsf(x) * half.x + fabsf(y) * half.y + fabsf(z) * half.z; };
            // The loop takes a chunk whose key is above this one to lie wholly between the near and far planes.
            const float inside = 2.0f * (camera.nearPlane + 1.0f) +
                                 (fabsf(camera.position.x) + fabsf(camera.position.y) + fabsf(camera.position.z)) * 1e-5f;

            for (uint32_t i = 0; i < count; ++i)
            {
                const MeshChunk &chunk = mesh.getChunk(i);
                const Vector3 low(chunk.minX * scale, chunk.minY * scale, chunk.minZ * scale);
                const Vector3 high(chunk.maxX * scale, chunk.maxY * scale, chunk.maxZ * scale);
                const Vector3 center = toWorld.transformNoDiv((low + high) * 0.5f), localHalf = (high - low) * 0.5f;
                const float *m = toWorld.m;
                const Vector3 half(reach(m[0], m[4], m[8], localHalf), reach(m[1], m[5], m[9], localHalf),
                                   reach(m[2], m[6], m[10], localHalf));

                const float middle = depth.at(center), extent = reach(depth.x, depth.y, depth.z, half);
                const float nearest = middle + extent, farthest = middle - extent;
                if (farthest > ::sdk::flat_detail::nearest || nearest < ::sdk::flat_detail::farthest)
                    continue;

                // All of its faces look away when the cone around their normals does.
                if (cullBack && chunk.coneSin > 0)
                {
                    const Vector3 axis = Culling::transformDirection(toWorld, PackedNormal(chunk.coneNormal).get());
                    const float length = sqrtf(axis.lengthSquared());
                    if (length > 1e-8f && axis.dot(forward) >= length * (static_cast<float>(chunk.coneSin) * (1.0f / 255.0f) + 0.004f))
                        continue;
                }

                ChunkBandRecord record{};
                record.chunkIdx = static_cast<uint16_t>(i);
                // Padded by one pixel.
                const auto bounds = [](float at, float around, int limit, int16_t &first, int16_t &last)
                {
                    const float from = at - around - 1.0f, to = at + around + 1.0f, end = static_cast<float>(limit - 1);
                    if (to < 0.0f || from > end)
                        return false;
                    first = static_cast<int16_t>(std::max(from, 0.0f));
                    last = static_cast<int16_t>(std::min(to, end));
                    return true;
                };
                const float *v = toClip.m;
                const float x = halfWidth + halfWidth * (v[0] * center.x + v[4] * center.y + v[8] * center.z + v[12]);
                const float y = halfHeight - halfHeight * (v[1] * center.x + v[5] * center.y + v[9] * center.z + v[13]);
                if (!bounds(x, halfWidth * reach(v[0], v[4], v[8], half), SCREEN_WIDTH, record.minX, record.maxX) ||
                    !bounds(y, halfHeight * reach(v[1], v[5], v[9], half), SCREEN_HEIGHT, record.minY, record.maxY))
                    continue;
                record.minBand = static_cast<uint8_t>(record.minY / SCREEN_BAND_HEIGHT);
                record.maxBand = static_cast<uint8_t>(record.maxY / SCREEN_BAND_HEIGHT);
                record.nearestDepth = ::sdk::occlusion_detail::nearest_depth(farthest, nearest);
                const float behind = std::max(::sdk::flat_detail::nearest - nearest, 0.0f);
                const bool cutNear = nearest > ::sdk::flat_detail::nearest, cutFar = farthest < ::sdk::flat_detail::farthest;
                record.nearEyeZ = cutNear && cutFar ? reachesThrough
                                  : cutNear || cutFar ? inside * behind * (1.0f / 65536.0f)
                                                      : inside * 1.01f + behind;
                cache.records[cache.visibleCount++] = record;
            }
            std::sort(cache.records, cache.records + cache.visibleCount, [](const ChunkBandRecord &a, const ChunkBandRecord &b)
                      { return a.nearEyeZ != b.nearEyeZ ? a.nearEyeZ < b.nearEyeZ : a.chunkIdx < b.chunkIdx; });
            return true;
        }

        void projectFlat(const Camera &camera, const Matrix4x4 &toClip, const Vector3 *world, Vector3 *screen, uint32_t count) noexcept
        {
            const float halfWidth = static_cast<float>(SCREEN_WIDTH) * 0.5f, halfHeight = static_cast<float>(SCREEN_HEIGHT) * 0.5f;
            const float *v = toClip.m;
            const float x0 = v[0] * halfWidth, x1 = v[4] * halfWidth, x2 = v[8] * halfWidth, x3 = v[12] * halfWidth + halfWidth;
            const float y0 = v[1] * halfHeight, y1 = v[5] * halfHeight, y2 = v[9] * halfHeight, y3 = halfHeight - v[13] * halfHeight;
            const auto depth = camera.flatDepth;
            for (uint32_t i = 0; i < count; ++i)
            {
                const Vector3 p = world[i];
                screen[i] = Vector3(x0 * p.x + x1 * p.y + x2 * p.z + x3, y3 - (y0 * p.x + y1 * p.y + y2 * p.z), depth.at(p));
            }
        }

        void placeChunk(const Mesh &mesh, const MeshChunk &chunk, const Matrix4x4 &toWorld, Vector3 *world) noexcept
        {
            const ChunkPosDecode decode = Mesh::chunkPosDecode(chunk, mesh.getQScale());
            const uint8_t *records = mesh.chunkPositions(chunk);
            const uint32_t size = Mesh::posRecordSize(chunk);
            for (uint32_t i = 0; i < chunk.posCount; ++i)
                world[i] = toWorld.transformNoDiv(Mesh::chunkPosition(chunk, decode, records + i * size));
        }
    }

    // The loop over a mesh's chunks drops a triangle whose corners are all out of range, but those of a large
    // floor can be too near and too far. This draws one chunk again for such triangles alone: corners that are
    // not too near get a depth that no longer counts as out of range, and that never wins a depth test.
    void Renderer::drawThroughFlat(int bandIndex, const BandCullItem &item, const ChunkBandRecord &record, Vector3 *screen) noexcept
    {
        ChunkBandCache &visible = item.inst->chunkBandCache();
        const uint32_t corners = item.inst->getMesh()->getChunk(record.chunkIdx).posCount;
        for (uint32_t i = 0; i < corners; ++i)
            if (screen[i].z <= ::sdk::flat_detail::nearest)
                screen[i].z = 0.5f;
        const ChunkBandRecord first = visible.records[0];
        const uint16_t count = visible.visibleCount;
        visible.records[0] = record;
        visible.visibleCount = 1;
        drawBandInstances(bandIndex, &item, 1);
        visible.records[0] = first;
        visible.visibleCount = count;
    }

    void Renderer::drawFlatInstance(int bandIndex, const BandCullItem &item) noexcept
    {
        MeshInstance &instance = *item.inst;
        const Mesh &mesh = *instance.getMesh();
        const Camera &camera = cameras[activeCameraIndex];
        ChunkBandCache &visible = instance.chunkBandCache();
        const uint32_t version = instance.version();
        if ((visible.frameStamp != g_frameStamp || visible.instanceVersion != version) &&
            !findFlatChunks(*this, camera, instance, visible))
            return;
        if (!visible.visibleCount)
            return;

        // The same choice as in the loop: one window for all vertices, or for one chunk at a time.
        const uint32_t positions = mesh.numVertices(), attributes = mesh.numAttrs();
        const bool whole = positions <= 65535u && attributes <= 65535u;
        DrawCache &cache = instance.drawCache();
        if (!cache.ensureCapacity(static_cast<uint16_t>(whole ? positions : mesh.maxChunkPosCount()),
                                  static_cast<uint16_t>(whole ? attributes : mesh.maxChunkAttrCount()), true))
            return;
        Vector3 *const world = cache.worldVerts(), *const screen = cache.screenVerts();
        const Matrix4x4 &toWorld = instance.transform();
        const auto inBand = [bandIndex](const ChunkBandRecord &record)
        { return bandIndex >= record.minBand && bandIndex <= record.maxBand; };

        if (DrawCache::ChunkProjection *const layout = whole ? cache.ensureMeshLayout(mesh) : nullptr)
        {
            for (uint32_t i = 0; i < visible.visibleCount; ++i)
            {
                const ChunkBandRecord &record = visible.records[i];
                auto &state = layout[record.chunkIdx];
                const bool placed = state.transformVersion == version;
                if (!inBand(record) || (placed && state.frameStamp == g_frameStamp))
                    continue;
                const MeshChunk &chunk = mesh.getChunk(record.chunkIdx);
                if (!placed)
                    placeChunk(mesh, chunk, toWorld, world + state.positionBase);
                projectFlat(camera, viewProjMatrix, world + state.positionBase, screen + state.positionBase, chunk.posCount);
                state.transformVersion = version;
                state.frameStamp = g_frameStamp;
            }
            drawBandInstances(bandIndex, &item, 1);
            for (uint32_t i = 0; i < visible.visibleCount; ++i)
            {
                const ChunkBandRecord record = visible.records[i];
                if (record.nearEyeZ != reachesThrough || !inBand(record))
                    continue;
                auto &state = layout[record.chunkIdx];
                drawThroughFlat(bandIndex, item, record, screen + state.positionBase);
                // The next band needs the true depths again.
                state.frameStamp = 0;
            }
            return;
        }

        // The window holds one chunk, so the loop gets to see one chunk at a time.
        const NormalMatrix normals(toWorld);
        const ChunkBandRecord first = visible.records[0];
        const uint16_t count = visible.visibleCount;
        visible.visibleCount = 1;
        for (uint32_t i = 0; i < count; ++i)
        {
            const ChunkBandRecord record = i ? visible.records[i] : first;
            if (!inBand(record))
                continue;
            const MeshChunk &chunk = mesh.getChunk(record.chunkIdx);
            placeChunk(mesh, chunk, toWorld, world);
            projectFlat(camera, viewProjMatrix, world, screen, chunk.posCount);
            const uint8_t *attributeRecords = mesh.chunkAttrs(chunk);
            const uint32_t size = mesh.attrRecordSize();
            for (uint32_t a = 0; a < chunk.attrCount; ++a)
                cache.worldNormals()[a] = normals.transform(mesh.attrNormal(attributeRecords + a * size));
            visible.records[0] = record;
            visible.currentChunkIdx = record.chunkIdx;
            drawBandInstances(bandIndex, &item, 1);
            if (record.nearEyeZ == reachesThrough)
                drawThroughFlat(bandIndex, item, record, screen);
        }
        visible.records[0] = first;
        visible.visibleCount = count;
    }
}
