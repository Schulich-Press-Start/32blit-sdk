# Pip3D 498ceee4 patch: upstream re-projects whole meshes per band, thrashing one vertex window.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Private chunk-granular mesh projection cache for Pip3D
# 498ceee4b8a5f0384d6d6cf3e2508d288dc47393. Include after ProjectionAspect.
# World positions/normals follow the instance pose; screen positions follow each
# frame, including moving cameras. Only visible chunks are prepared, once each;
# rasterization, lighting, clipping, depth, texture/mip sampling and order stay put.
# Larger meshes use the same retained vertex cache instead of thrashing a single
# chunk window across bands. Storage remains bounded by DrawCache's uint16 counts.
function(blit3d_adapt_mesh_projection_source relative upstream_hash output_hash)
    set(source "${blit3d_pip_root}/${relative}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 source_hash "${content}")
    if(NOT source_hash STREQUAL upstream_hash)
        message(FATAL_ERROR "Blit3D mesh projection cache requires pinned ${relative}; normalized SHA256=${source_hash}")
    endif()
    if(relative STREQUAL "Rendering/Pipeline/DrawCache.hpp")
        string(REPLACE [=[    class Vector3;]=]
            [=[    class Vector3;
    class Mesh;]=] content "${content}")
        string(REPLACE [=[        enum class ProjState : uint8_t]=]
            [=[        // Full-mesh windows retain each visible chunk independently. Positions
        // and normals follow the pose; projection follows the current frame.
        struct ChunkProjection
        {
            uint32_t positionBase;
            uint32_t normalBase;
            uint32_t transformVersion;
            uint32_t normalVersion;
            uint32_t frameStamp;
        };
        PIP3D_HOT ChunkProjection *ensureMeshLayout(const Mesh &mesh) noexcept;

        enum class ProjState : uint8_t]=] content "${content}")
        string(REPLACE [=[        PIP3D_FORCE_INLINE void invalidateWorldVerts() noexcept { cachedTransformVersion_ = 0; }]=]
            [=[        PIP3D_FORCE_INLINE void invalidateWorldVerts() noexcept
        {
            cachedTransformVersion_ = 0;
            meshLayoutSource_ = nullptr;
        }]=] content "${content}")
        string(REPLACE [=[            screenVertsFrameStamp_ = 0;]=]
            [=[            screenVertsFrameStamp_ = 0;
            // Shadows share screenVerts_; none of its chunk projections survive.
            meshLayoutSource_ = nullptr;]=] content "${content}")
        string(REPLACE [=[        Vector3 *storage_ = nullptr;]=]
            [=[        ChunkProjection *meshLayout_ = nullptr;
        const Mesh *meshLayoutSource_ = nullptr;
        uint16_t meshLayoutCapacity_ = 0;
        Vector3 *storage_ = nullptr;]=] content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/DrawCache.cpp")
        string(REPLACE [=[#include "Math/Algebra.hpp"]=]
            [=[#include "Math/Algebra.hpp"
#include "Geometry/Mesh.hpp"]=] content "${content}")
        string(REPLACE [=[        safeFree(storage_);

        if (probeData_)]=]
            [=[        safeFree(storage_);
        if (meshLayout_)
            MemUtils::freeData(meshLayout_);

        if (probeData_)]=] content "${content}")
        string(REPLACE [=[    Vector3 *DrawCache::acquireShadowVerts(uint32_t gen, uint16_t count,]=]
            [=[    DrawCache::ChunkProjection *DrawCache::ensureMeshLayout(const Mesh &mesh) noexcept
    {
        const uint32_t count = mesh.numChunks();
        if (count == 0 || count > 65535u)
            return nullptr;
        if (meshLayoutSource_ == &mesh && meshLayout_ && meshLayoutCapacity_ >= count)
            return meshLayout_;
        if (!meshLayout_ || meshLayoutCapacity_ < count)
        {
            auto *grown = static_cast<ChunkProjection *>(MemUtils::allocData(
                static_cast<size_t>(count) * sizeof(ChunkProjection), 4));
            if (!grown)
                return nullptr;
            if (meshLayout_)
                MemUtils::freeData(meshLayout_);
            meshLayout_ = grown;
            meshLayoutCapacity_ = static_cast<uint16_t>(count);
        }
        uint32_t positionBase = 0, normalBase = 0;
        for (uint32_t i = 0; i < count; ++i)
        {
            meshLayout_[i] = {positionBase, normalBase, 0, 0, 0};
            positionBase += mesh.getChunk(i).posCount;
            normalBase += mesh.getChunk(i).attrCount;
        }
        meshLayoutSource_ = &mesh;
        return meshLayout_;
    }

    Vector3 *DrawCache::acquireShadowVerts(uint32_t gen, uint16_t count,]=] content "${content}")
        string(REPLACE "\n            cachedTransformVersion_ = 0;"
            "\n            cachedTransformVersion_ = 0;\n            meshLayoutSource_ = nullptr;" content "${content}")
        string(REPLACE "\n        cachedTransformVersion_ = 0;"
            "\n        cachedTransformVersion_ = 0;\n        meshLayoutSource_ = nullptr;" content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/Pipeline.cpp")
        string(REPLACE [=[        constexpr uint16_t kProbeCacheMaxVerts = 512;]=]
            [=[        constexpr uint16_t kProbeCacheMaxVerts = 65535;]=] content "${content}")
        string(REPLACE [=[        NormalMatrix *const nmWorld =
            needsWorldNormals ? ::new (static_cast<void *>(nmStorage)) NormalMatrix(worldTransform) : nullptr;]=]
            [=[        NormalMatrix *nmWorld = nullptr;
        const auto normalMatrix = [&]() -> const NormalMatrix &
        {
            if (!nmWorld)
                nmWorld = ::new (static_cast<void *>(nmStorage)) NormalMatrix(worldTransform);
            return *nmWorld;
        };]=] content "${content}")
        string(REPLACE [=[        const bool mergedWindow = (totalPos > 0 && totalPos <= 256 && totalAttr <= 256);
        const uint32_t windowPos = mergedWindow ? totalPos : maxChunkPos;
        const uint32_t windowAttr = mergedWindow ? totalAttr : maxChunkAttr;]=]
            [=[        // DrawCache's counts are uint16_t. Keep the existing chunk-window path
        // beyond that representation, rather than imposing a 256-vertex cutoff.
        const bool fullWindow = (totalPos > 0 && totalPos <= 65535u && totalAttr <= 65535u);
        const uint32_t windowPos = fullWindow ? totalPos : maxChunkPos;
        const uint32_t windowAttr = fullWindow ? totalAttr : maxChunkAttr;]=] content "${content}")
        string(REPLACE [=[        const int32_t bandIndex32 = static_cast<int32_t>(g_bandOffsetY)]=]
            [=[        DrawCache::ChunkProjection *layout = (fullWindow && worldVerts && screenVerts)
                                                   ? cache->ensureMeshLayout(*mesh) : nullptr;
        const bool mergedWindow = (layout != nullptr);

        const int32_t bandIndex32 = static_cast<int32_t>(g_bandOffsetY)]=] content "${content}")
        string(REPLACE [=[            cache->invalidateWorldVerts();
        }

        const float qScale]=]
            [=[            cache->invalidateWorldVerts();
            if (mergedWindow)
                layout = cache->ensureMeshLayout(*mesh);
        }

        const float qScale]=] content "${content}")
        string(REPLACE [=[        const auto indexPosBase = [&](uint32_t ci) -> uint32_t
        {
            uint32_t s = 0;
            for (uint32_t j = 0; j < ci; ++j)
                s += chunks[j].posCount;
            return s;
        };
        const auto indexNormBase = [&](uint32_t ci) -> uint32_t
        {
            uint32_t s = 0;
            for (uint32_t j = 0; j < ci; ++j)
                s += chunks[j].attrCount;
            return s;
        };

]=]
            [=[]=] content "${content}")
        string(REPLACE [=[                    if (mergedWindow)
                    {
                        const DrawCache::ProjState st = cache->beginProjection(frameStamp, instanceVersion);
                        if (st == DrawCache::ProjState::NeedsTransformAndProject)
                        {

                            uint32_t fillPos = 0;
                            uint32_t fillNorm = 0;
                            for (uint32_t ci = 0; ci < chunkCount; ++ci)
                            {
                                const MeshChunk &ck = chunks[ci];
                                const ChunkPosDecode dec = Mesh::chunkPosDecode(ck, qScale);
                                const uint8_t *recs = mesh->chunkPositions(ck);
                                const uint32_t recSize = Mesh::posRecordSize(ck);
                                for (uint16_t i = 0; i < ck.posCount; ++i)
                                {
                                    const Vector3 world = worldTransform.transformNoDiv(
                                        Mesh::chunkPosition(ck, dec, recs + static_cast<uint32_t>(i) * recSize));
                                    worldVerts[fillPos + i] = world;
                                    screenVerts[fillPos + i] = CameraController::project(world, viewProjMatrix,
                                                                                         viewportHalfWidth, viewportHalfHeight, 0, 0);
                                }
                                if (needsWorldNormals && worldNormals)
                                {
                                    const uint8_t *arecs = mesh->chunkAttrs(ck);
                                    const uint32_t arecSize = mesh->attrRecordSize();
                                    for (uint16_t a = 0; a < ck.attrCount; ++a)
                                        worldNormals[fillNorm + a] = nmWorld->transform(
                                            mesh->attrNormal(arecs + static_cast<uint32_t>(a) * arecSize));
                                }
                                if (useProbeCache)
                                    sampleProbes(probeCache.data, fillPos, ck.posCount);
                                fillPos += ck.posCount;
                                fillNorm += ck.attrCount;
                            }
                            cache->commitProjection(frameStamp, instanceVersion);
                        }
                        else if (st == DrawCache::ProjState::NeedsReproject)
                        {

                            for (uint16_t kk = 0; kk < chunkCache.visibleCount; ++kk)
                            {
                                const uint32_t visChunkIdx = chunkCache.records[kk].chunkIdx;
                                const MeshChunk &ck = chunks[visChunkIdx];
                                const uint32_t base = indexPosBase(visChunkIdx);
                                for (uint16_t i = 0; i < ck.posCount; ++i)
                                {
                                    screenVerts[base + i] = CameraController::project(worldVerts[base + i], viewProjMatrix,
                                                                                      viewportHalfWidth, viewportHalfHeight, 0, 0);
                                }
                            }
                            cache->commitProjection(frameStamp, instanceVersion);
                        }
                    }
]=]
            [=[                    if (mergedWindow)
                    {
                        auto &projection = layout[rec.chunkIdx];
                        const uint32_t base = projection.positionBase;
                        if (projection.transformVersion != instanceVersion)
                        {
                            for (uint16_t i = 0; i < chunkPosCount; ++i)
                            {
                                const Vector3 world = worldTransform.transformNoDiv(
                                    Mesh::chunkPosition(chunk, posDecode, posBase + static_cast<uint32_t>(i) * posRecSize));
                                worldVerts[base + i] = world;
                                screenVerts[base + i] = CameraController::project(world, viewProjMatrix,
                                                                                  viewportHalfWidth, viewportHalfHeight, 0, 0);
                            }
                            if (useProbeCache)
                                sampleProbes(probeCache.data, base, chunkPosCount);
                            projection.transformVersion = instanceVersion;
                            projection.frameStamp = frameStamp;
                        }
                        else if (projection.frameStamp != frameStamp)
                        {
                            for (uint16_t i = 0; i < chunkPosCount; ++i)
                                screenVerts[base + i] = CameraController::project(worldVerts[base + i], viewProjMatrix,
                                                                                  viewportHalfWidth, viewportHalfHeight, 0, 0);
                            projection.frameStamp = frameStamp;
                        }
                        // Flat drawing can update positions without updating normals.
                        // A later Gouraud/Phong draw must follow its own pose version.
                        if (needsWorldNormals && worldNormals && projection.normalVersion != instanceVersion)
                        {
                            const NormalMatrix &nm = normalMatrix();
                            for (uint16_t a = 0; a < chunk.attrCount; ++a)
                                worldNormals[projection.normalBase + a] = nm.transform(
                                    mesh->attrNormal(attrBase + static_cast<uint32_t>(a) * attrRecSize));
                            projection.normalVersion = instanceVersion;
                        }
                    }
]=] content "${content}")
        string(REPLACE [=[worldNormals[a] = nmWorld->transform(]=]
            [=[worldNormals[a] = normalMatrix().transform(]=] content "${content}")
        string(REPLACE [=[ctx.winPosBase = mergedWindow ? indexPosBase(rec.chunkIdx) : 0u;]=]
            [=[ctx.winPosBase = mergedWindow ? layout[rec.chunkIdx].positionBase : 0u;]=] content "${content}")
        string(REPLACE [=[ctx.winNormBase = mergedWindow ? indexNormBase(rec.chunkIdx) : 0u;]=]
            [=[ctx.winNormBase = mergedWindow ? layout[rec.chunkIdx].normalBase : 0u;]=] content "${content}")
    endif()
    string(SHA256 patched_hash "${content}")
    if(NOT patched_hash STREQUAL output_hash)
        message(FATAL_ERROR "Blit3D versioned mesh projection patch failed for ${relative}; normalized SHA256=${patched_hash}")
    endif()
    set(output "${blit3d_patched_include}/${relative}")
    get_filename_component(output_directory "${output}" DIRECTORY)
    file(MAKE_DIRECTORY "${output_directory}")
    if(EXISTS "${output}")
        file(READ "${output}" existing)
        if(existing STREQUAL content)
            return()
        endif()
    endif()
    file(WRITE "${output}" "${content}")
endfunction()

blit3d_adapt_mesh_projection_source("Rendering/Pipeline/DrawCache.hpp"
    35c2ec400618f8dd612081b9bb608be907087ea32935f5438d20790ab522bb2e
    8e6325816a1a05b896d6463416926593c68289f22cb1b5e62c314b19dceb2a4b)
blit3d_adapt_mesh_projection_source("Rendering/Pipeline/DrawCache.cpp"
    db532a50417c9f9ab7b345b0387aec0574ccc89f8f2138f2efdbf18bb45e61d8
    2811dee26b07af065214f8608b017369e5c711617979f63dbe5858a62f624f1e)
blit3d_adapt_mesh_projection_source("Rendering/Pipeline/Pipeline.cpp"
    647e1378fe51cc034e36a3c294c06111e715216429132c654ec08ef5b803cecd
    520ef0d5862d566d8891a14beaba9351817d1a6ef674c877cd3f8c4edc291baf)

set(blit3d_mesh_draw_cache_source "${blit3d_patched_include}/Rendering/Pipeline/DrawCache.cpp")
set(blit3d_mesh_pipeline_source "${blit3d_patched_include}/Rendering/Pipeline/Pipeline.cpp")
