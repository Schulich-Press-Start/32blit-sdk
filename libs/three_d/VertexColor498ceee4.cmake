# Pip3D 498ceee4 patch: upstream colours a mesh per instance/submesh only, with no per-vertex colour.
# When the Pip3D pin changes, re-check upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Optional per-face-corner RGB8 colours, composed after MeshFilter498ceee4 (the last Instance.hpp and
# Pipeline.cpp adaptation). Instances borrow the renderer-owned array; null keeps the uncoloured path.
# Normalize and pin both sides; only private staging is changed.
function(blit3d_adapt_vertex_color relative expected_hash output_hash)
    set(source "${blit3d_patched_include}/${relative}")
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 source_hash "${content}")
    if(NOT source_hash STREQUAL expected_hash)
        message(FATAL_ERROR "Blit3D vertex colours require pinned ${relative}; normalized SHA256=${source_hash}")
    endif()
    if(relative STREQUAL "Geometry/Instance.hpp")
        string(REPLACE [=[        PIP3D_FORCE_INLINE void setPixelArtSampling(bool enabled) noexcept]=]
            [=[        PIP3D_FORCE_INLINE void setCornerColors(const uint8_t *colors) noexcept
        {
            cornerColors_ = colors;
        }
        [[nodiscard]] PIP3D_FORCE_INLINE const uint8_t *cornerColors() const noexcept
        {
            return cornerColors_;
        }
        PIP3D_FORCE_INLINE void setPixelArtSampling(bool enabled) noexcept]=]
            content "${content}")
        string(REPLACE [=[        bool pixelArtSampling_ = false;]=]
            [=[        bool pixelArtSampling_ = false;
        const uint8_t *cornerColors_ = nullptr;]=]
            content "${content}")
    elseif(relative STREQUAL "Rendering/Pipeline/Pipeline.cpp")
        string(REPLACE [=[        struct FaceDrawCtx
        {]=]
            [=[        // Exact c / 255 for vertex colour channels, so white is exactly 1.0 and leaves colours unchanged.
        struct UnitColorTable
        {
            float value[256];
        };
        constexpr UnitColorTable makeUnitColorTable() noexcept
        {
            UnitColorTable table{};
            for (int i = 0; i < 256; ++i)
                table.value[i] = static_cast<float>(i) / 255.0f;
            return table;
        }
        constexpr UnitColorTable kUnitColor = makeUnitColorTable();

        struct FaceDrawCtx
        {]=]
            content "${content}")
        string(REPLACE [=[                    faceB = ctx.instB * sb;
                }
            }
]=]
            [=[                    faceB = ctx.instB * sb;
                }
            }

            // Optional vertex colours, RGB8 per face corner in source face order. Smooth (Gouraud)
            // shading lights each corner's colour times the material colour and the rasterizer
            // interpolates the result; every other path uses the corner average once per face.
            // Either way the per-pixel work is unchanged.
            float baseR0 = faceR, baseG0 = faceG, baseB0 = faceB;
            float baseR1 = faceR, baseG1 = faceG, baseB1 = faceB;
            float baseR2 = faceR, baseG2 = faceG, baseB2 = faceB;
            if constexpr (VertexColors)
            {
                const uint8_t *corner = ctx.instance->cornerColors() + static_cast<size_t>(faceIdx) * 9u;
                if (ctx.effectiveMode == SHADING_GOURAUD && !ctx.lmActive)
                {
                    baseR0 = faceR * kUnitColor.value[corner[0]];
                    baseG0 = faceG * kUnitColor.value[corner[1]];
                    baseB0 = faceB * kUnitColor.value[corner[2]];
                    baseR1 = faceR * kUnitColor.value[corner[3]];
                    baseG1 = faceG * kUnitColor.value[corner[4]];
                    baseB1 = faceB * kUnitColor.value[corner[5]];
                    baseR2 = faceR * kUnitColor.value[corner[6]];
                    baseG2 = faceG * kUnitColor.value[corner[7]];
                    baseB2 = faceB * kUnitColor.value[corner[8]];
                }
                else
                {
                    // Rounded integer average: three equal corners keep exactly their own colour.
                    faceR *= kUnitColor.value[(corner[0] + corner[3] + corner[6] + 1u) / 3u];
                    faceG *= kUnitColor.value[(corner[1] + corner[4] + corner[7] + 1u) / 3u];
                    faceB *= kUnitColor.value[(corner[2] + corner[5] + corner[8] + 1u) / 3u];
                }
            }
]=]
            content "${content}")
        # Uncoloured meshes instantiate the original face body; select once per chunk, not per face.
        string(REPLACE [=[        PIP3D_HOT PIP3D_FORCE_INLINE static void drawMeshFace(FaceDrawCtx &ctx,]=]
            [=[        template <bool VertexColors>
        PIP3D_HOT PIP3D_FORCE_INLINE static void drawMeshFace(FaceDrawCtx &ctx,]=]
            content "${content}")
        string(REPLACE [=[                for (uint16_t fi = 0; fi < chunkFCount; ++fi)
                    drawMeshFace(ctx, probes, chunkFOffset + fi);]=]
            [=[                if (instance->cornerColors())
                {
                    for (uint16_t fi = 0; fi < chunkFCount; ++fi)
                        drawMeshFace<true>(ctx, probes, chunkFOffset + fi);
                }
                else
                {
                    for (uint16_t fi = 0; fi < chunkFCount; ++fi)
                        drawMeshFace<false>(ctx, probes, chunkFOffset + fi);
                }]=]
            content "${content}")
        # Only the two Gouraud blocks (textured and untextured) light per corner from faceR/G/B.
        foreach(corner IN ITEMS 0 1 2)
            string(REPLACE "faceR, faceG, faceB, p${corner}, lr${corner}"
                "baseR${corner}, baseG${corner}, baseB${corner}, p${corner}, lr${corner}"
                content "${content}")
            string(REPLACE "ctx.localLightCount, faceR, faceG, faceB, lr${corner}"
                "ctx.localLightCount, baseR${corner}, baseG${corner}, baseB${corner}, lr${corner}"
                content "${content}")
        endforeach()
    endif()
    string(SHA256 patched_hash "${content}")
    if(NOT patched_hash STREQUAL output_hash)
        message(FATAL_ERROR "Blit3D versioned vertex colour patch failed for ${relative}; normalized SHA256=${patched_hash}")
    endif()
    # Dependencies.cmake copies only changed final bytes to compiler inputs.
    file(WRITE "${source}" "${content}")
endfunction()

blit3d_adapt_vertex_color("Geometry/Instance.hpp"
    260f40d4cffa0d05ed65222382f4649ccee07167abdc8507346101110edb5ff4
    bd4549e948ebe2dd31974159c9c7376b0db299d0c3bdcc6ad20e7bce90e14ed2)
blit3d_adapt_vertex_color("Rendering/Pipeline/Pipeline.cpp"
    76f0e88e8e5616d8d3c961562bc3f425fae810a68683b02f3f52884038a6cf2b
    6dc97973bd198d39037d9843f0935e8c1ecb9eec89feb18be86bfa15d8347a19)
