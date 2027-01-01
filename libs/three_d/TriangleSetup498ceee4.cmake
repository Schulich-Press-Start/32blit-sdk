# Pip3D 498ceee4 patch: upstream spends more on setting up a small triangle than on its pixels.
# When the Pip3D pin changes, re-derive every block below; each must match exactly once.
# Include last: these blocks edit the sources as every other overlay left them.
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/triangle_setup.hpp"
    "${blit3d_patched_include}/BlitTriangleSetup.hpp" COPYONLY)
set(blit3d_textured_raster "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Textured.hpp")
set(blit3d_lightmap_raster "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Lightmap.hpp")

# Rows come from BlitRasterMath.hpp, which walks both edges in one NEON register.
file(READ "${blit3d_textured_raster}" content)
string(FIND "${content}" "            template <typename SpanFn>\n" rows_begin)
string(FIND "${content}" "        }\n\n        PIP3D_HOT inline bool IRAM_ATTR fillTriangleTextured(" rows_end)
if(rows_begin EQUAL -1 OR rows_end LESS rows_begin)
    message(FATAL_ERROR "Blit3D triangle setup: upstream row loop not found")
endif()
string(SUBSTRING "${content}" 0 ${rows_begin} before_rows)
string(SUBSTRING "${content}" ${rows_end} -1 after_rows)
set(content "${before_rows}${after_rows}")
blit3d_replace_once(content "detail::rasterizeTriangleRows(" "::sdk::raster_detail::rasterize_rows(" "textured rows")

# Upstream captures 24 by-value floats by reference, so every use loads a pointer and then the float,
# and sorting swaps nine pairs of them. Corners in memory sort by swapping pointers instead. Each
# mapping becomes its own function that only pays for the values it uses.
string(FIND "${content}" "        PIP3D_HOT inline bool IRAM_ATTR fillTriangleTextured(" head_begin)
string(FIND "${content}" "            const float invDet = FastMath::fastReciprocal(det);" head_end)
if(head_begin EQUAL -1 OR head_end LESS head_begin)
    message(FATAL_ERROR "Blit3D triangle setup: upstream textured triangle head not found")
endif()
string(SUBSTRING "${content}" 0 ${head_begin} before_head)
string(SUBSTRING "${content}" ${head_end} -1 after_head)
set(content "${before_head}        using TexturedCorner = ::sdk::triangle_setup_detail::Corner;

        template <bool Affine, bool PixelArt>
        PIP3D_NOINLINE_HOT static bool IRAM_ATTR fillTexturedCorners(
            const TexturedCorner *c0, const TexturedCorner *c1, const TexturedCorner *c2,
            const Texture &tex, uint16_t *frameBuffer, ZBuffer *zBuffer, const DisplayConfig &config) noexcept
        {
            namespace setup = ::sdk::triangle_setup_detail;
            const int16_t width = config.width;

            setup::sort_by_y(c0, c1, c2);
            const setup::Rows rows = setup::covered_rows(*c0, *c1, *c2, config.height);
            if (rows.top == rows.bottom)
            {
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
                if(auto *p=sdk::raster_profile_detail::current) ++p->triangles, ++p->no_y_rows;
#endif
                return true;
            }

            const float x0 = c0->x, x1 = c1->x, x2 = c2->x;
            const float y0 = c0->y, y1 = c1->y, y2 = c2->y;
            const float dx02 = x0 - x2;
            const float dy12 = y1 - y2;
            const float dy02 = y0 - y2;
            const float dx12 = x1 - x2;

            const float det = dx02 * dy12 - dy02 * dx12;
            if (unlikely(fabsf(det) < 1e-6f))
                return false;

#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
            if(auto *p=sdk::raster_profile_detail::current) ++p->triangles;
#endif
            const float z0 = c0->z, z1 = c1->z, z2 = c2->z;
            const float &u0 = c0->u, &u1 = c1->u, &u2 = c2->u;
            const float &v0 = c0->v, &v1 = c1->v, &v2 = c2->v;
            const float &w0 = c0->w, &w1 = c1->w, &w2 = c2->w;
            const float &lr0 = c0->r, &lr1 = c1->r, &lr2 = c2->r;
            const float &lg0 = c0->g, &lg1 = c1->g, &lg2 = c2->g;
            const float &lb0 = c0->b, &lb1 = c1->b, &lb2 = c2->b;
${after_head}")
blit3d_replace_once(content "#include \"BlitRasterMath.hpp\"\n"
    "#include \"BlitRasterMath.hpp\"\n#include \"BlitTriangleSetup.hpp\"\n" "textured setup include")
blit3d_replace_once(content [=[            const bool constantU = u0 == u1 && u1 == u2;
            const bool constantV = v0 == v1 && v1 == v2;]=]
    [=[            const bool constantU = setup::all_equal(u0, u1, u2);
            const bool constantV = setup::all_equal(v0, v1, v2);]=] "constant coordinates")
blit3d_replace_once(content "PixelArt ? 0.0f : truncf(u0)" "PixelArt ? 0.0f : setup::whole(u0)" "u origin")
blit3d_replace_once(content "PixelArt ? 0.0f : truncf(v0)" "PixelArt ? 0.0f : setup::whole(v0)" "v origin")
string(FIND "${content}" "            const bool flatLight =\n" light_begin)
string(FIND "${content}" "            float dlr_dx = 0.0f, dlg_dx = 0.0f, dlb_dx = 0.0f;" light_end)
if(light_begin EQUAL -1 OR light_end LESS light_begin)
    message(FATAL_ERROR "Blit3D triangle setup: upstream flat light test not found")
endif()
string(SUBSTRING "${content}" 0 ${light_begin} before_light)
string(SUBSTRING "${content}" ${light_end} -1 after_light)
set(content "${before_light}            const bool flatLight = setup::same_light(*c0, *c1, *c2);
            const setup::Weights flat = flatLight ? setup::light_weights(*c0) : setup::Weights{};
            const uint32_t flatRw = flat.r, flatGw = flat.g, flatBw = flat.b;

${after_light}")

# One call site per specialization, so expanding the span body costs no code and saves reloading
# about thirty constants and seven caller-saved floats on every row.
blit3d_replace_once(content
    "[=]<bool Simple, bool Flat, bool Cutout = false>(int y, int16_t x_start, int16_t x_end)\n"
    "[=]<bool Simple, bool Flat, bool Cutout = false>(int y, int16_t x_start, int16_t x_end) BLIT3D_INLINE_LAMBDA\n"
    "span body")
blit3d_replace_once(content "auto drawRows = [&]<bool Simple, bool Flat, bool Cutout = false>()\n"
    "auto drawRows = [&]<bool Simple, bool Flat, bool Cutout = false>() BLIT3D_INLINE_LAMBDA\n" "row dispatch")
blit3d_replace_once(content "::sdk::raster_detail::rasterize_rows(runTop, clampStartY_top, endTopExclusive,
                                              runBottom, clampStartY_bottom, endBottomExclusive,
                                              x0, y0, x1, y1, x2, y2, width,
                                              [&](int y, int16_t x_start, int16_t x_end)\n"
    "::sdk::raster_detail::rasterize_rows(rows.top < rows.middle, rows.top, rows.middle,
                                              rows.middle < rows.bottom, rows.middle, rows.bottom,
                                              x0, y0, x1, y1, x2, y2, width,
                                              [&](int y, int16_t x_start, int16_t x_end) BLIT3D_INLINE_LAMBDA\n"
    "textured row ranges")

# A simple perspective span only gets here when q does not change along the row, as on floors and
# walls that face the camera squarely, so the next chunk has the same reciprocal.
blit3d_replace_once(content "const float next_w = Affine ? 1.0f : FastMath::fastReciprocal(next_q);"
    "const float next_w = Affine ? 1.0f : Simple ? w_start : FastMath::fastReciprocal(next_q);" "constant q")

string(FIND "${content}" "            };\n            // Select once per triangle." tail_begin)
if(tail_begin EQUAL -1)
    message(FATAL_ERROR "Blit3D triangle setup: upstream mapping dispatch not found")
endif()
string(SUBSTRING "${content}" 0 ${tail_begin} content)
string(APPEND content [=[        }

        // Draws one textured triangle. Corners may come in any order.
        PIP3D_FORCE_INLINE bool fillTriangleTextured(
            const TexturedCorner &a, const TexturedCorner &b, const TexturedCorner &c,
            const Texture &tex, uint16_t *frameBuffer, ZBuffer *zBuffer, const DisplayConfig &config,
            bool affine, bool pixelArtSampling) noexcept
        {
            if (unlikely(pixelArtSampling))
                return affine ? fillTexturedCorners<true, true>(&a, &b, &c, tex, frameBuffer, zBuffer, config)
                              : fillTexturedCorners<false, true>(&a, &b, &c, tex, frameBuffer, zBuffer, config);
            return affine ? fillTexturedCorners<true, false>(&a, &b, &c, tex, frameBuffer, zBuffer, config)
                          : fillTexturedCorners<false, false>(&a, &b, &c, tex, frameBuffer, zBuffer, config);
        }

        PIP3D_HOT inline bool IRAM_ATTR fillTriangleTextured(float x0, float y0, float z0,
                                                             float x1, float y1, float z1,
                                                             float x2, float y2, float z2,
                                                             float u0, float v0,
                                                             float u1, float v1,
                                                             float u2, float v2,
                                                             float w0, float w1, float w2,
                                                             float lr0, float lg0, float lb0,
                                                             float lr1, float lg1, float lb1,
                                                             float lr2, float lg2, float lb2,
                                                             const Texture &tex,
                                                             uint16_t *frameBuffer,
                                                             ZBuffer *zBuffer,
                                                             const DisplayConfig &config,
                                                             bool affine = false, bool pixelArtSampling = false)
        {
            if (unlikely(!frameBuffer || !zBuffer))
                return true;
            const TexturedCorner corners[3] = {{x0, y0, z0, w0, lr0, lg0, lb0, u0, v0},
                                               {x1, y1, z1, w1, lr1, lg1, lb1, u1, v1},
                                               {x2, y2, z2, w2, lr2, lg2, lb2, u2, v2}};
            return fillTriangleTextured(corners[0], corners[1], corners[2], tex, frameBuffer, zBuffer, config,
                                        affine, pixelArtSampling);
        }
    }
}
]=])
file(WRITE "${blit3d_textured_raster}" "${content}")

file(READ "${blit3d_lightmap_raster}" content)
blit3d_replace_once(content "detail::rasterizeTriangleRows(" "::sdk::raster_detail::rasterize_rows(" "lightmap rows")
file(WRITE "${blit3d_lightmap_raster}" "${content}")

set(blit3d_mesh_pipeline "${blit3d_patched_include}/Rendering/Pipeline/Pipeline.cpp")
file(READ "${blit3d_mesh_pipeline}" content)

# Reject triangles with integer comparisons, and only test what the chunk's box leaves open.
blit3d_replace_once(content "            bool testTriangles = false;\n" [=[            bool testTriangles = false;
            // What the current chunk's box leaves to test on each triangle.
            bool inFront = false, crossesBand = true, crossesSides = true;
]=] "face tests")
blit3d_replace_once(content [=[        template <bool VertexColors>
        PIP3D_HOT PIP3D_FORCE_INLINE static void drawMeshFace(]=] [=[        // Corner positions of the current face when the vertex cache could not be allocated.
        static BLIT3D_RENDER_LOCAL Vector3 g_uncachedWorld[3], g_uncachedScreen[3];

        template <bool VertexColors>
        PIP3D_HOT PIP3D_FORCE_INLINE static void drawMeshFace(]=] "uncached corners")
string(FIND "${content}" "            Vector3 v0, v1, v2;\n            if (likely(ctx.worldVerts))" face_begin)
string(FIND "${content}" "            ++ctx.statsTotal;\n" face_end)
if(face_begin EQUAL -1 OR face_end LESS face_begin)
    message(FATAL_ERROR "Blit3D triangle setup: upstream face rejection not found")
endif()
string(SUBSTRING "${content}" 0 ${face_begin} before_face)
string(SUBSTRING "${content}" ${face_end} -1 after_face)
set(face [=[            const Vector3 *world = g_uncachedWorld, *screen = g_uncachedScreen;
            uint32_t i0 = 0, i1 = 1, i2 = 2;
            if (likely(ctx.worldVerts && ctx.screenVerts))
            {
                world = ctx.worldVerts + ctx.winPosBase;
                screen = ctx.screenVerts + ctx.winPosBase;
                i0 = pi0;
                i1 = pi1;
                i2 = pi2;
            }
            else
            {
                const uint32_t corners[3] = {pi0, pi1, pi2};
                for (int i = 0; i < 3; ++i)
                {
                    g_uncachedWorld[i] = ctx.worldTransform.transformNoDiv(
                        Mesh::chunkPosition(*ctx.chunk, ctx.posDecode, ctx.posBase + corners[i] * ctx.posRecSize));
                    g_uncachedScreen[i] = CameraController::project(g_uncachedWorld[i], ctx.viewProjMatrix,
                                                                    ctx.viewportHalfWidth, ctx.viewportHalfHeight, 0, 0);
                }
            }
            const Vector3 &v0 = world[i0], &v1 = world[i1], &v2 = world[i2];
            const Vector3 &p0 = screen[i0], &p1 = screen[i1], &p2 = screen[i2];

            // Float bits order like the floats when one side is not negative, as every bound here is.
            // VFP comparisons would stall for their flags up to fourteen times per triangle.
            using ::sdk::triangle_setup_detail::float_bits;
            const auto misses = [&]() -> bool
            {
                if (ctx.crossesBand)
                {
                    const int32_t top = float_bits(ctx.bandTopF), bottom = ctx.bandBottomBits;
                    const int32_t y0 = float_bits(p0.y), y1 = float_bits(p1.y), y2 = float_bits(p2.y);
                    if ((y0 < top && y1 < top && y2 < top) || (y0 >= bottom && y1 >= bottom && y2 >= bottom))
                        return true;
                }
                if (ctx.crossesSides)
                {
                    const int32_t right = float_bits(ctx.viewportWidth);
                    const int32_t x0 = float_bits(p0.x), x1 = float_bits(p1.x), x2 = float_bits(p2.x);
                    if ((x0 < 0 && x1 < 0 && x2 < 0) || (x0 >= right && x1 >= right && x2 >= right))
                        return true;
                }
                return false;
            };
            // Screen positions mean nothing behind the near plane, so only a chunk that is wholly in
            // front may test them before the costlier facing test.
            if (likely(ctx.inFront) && misses())
                return;

            if (ctx.doBackfaceCull)
            {
                const float e1x = v1.x - v0.x, e1y = v1.y - v0.y, e1z = v1.z - v0.z;
                const float e2x = v2.x - v0.x, e2y = v2.y - v0.y, e2z = v2.z - v0.z;
                const float nx = e1y * e2z - e1z * e2y;
                const float ny = e1z * e2x - e1x * e2z;
                const float nz = e1x * e2y - e1y * e2x;
                const float vx = v0.x - camPos.x;
                const float vy = v0.y - camPos.y;
                const float vz = v0.z - camPos.z;
                if (nx * vx + ny * vy + nz * vz >= 0.0f)
                {
                    ++ctx.statsCulled;
                    return;
                }
            }

            bool partiallyClipped = false;
            if (unlikely(!ctx.inFront))
            {
                // Behind is a depth of zero or less, or one beyond the near plane's. Subtracting one
                // from the bits wraps zero and negative depths past every positive one.
                const uint32_t nearest = static_cast<uint32_t>(float_bits(ctx.nearZWThreshold));
                const auto behind = [&](const Vector3 &p)
                { return static_cast<uint32_t>(float_bits(p.z)) - 1u >= nearest; };
                const bool behind0 = behind(p0), behind1 = behind(p1), behind2 = behind(p2);
                if (behind0 && behind1 && behind2)
                {
                    ++ctx.statsCulled;
                    return;
                }
                partiallyClipped = behind0 || behind1 || behind2;
                if (!partiallyClipped && misses())
                    return;
            }

            if (ctx.testTriangles)
            {
                if (partiallyClipped)
                    g_coarseDepth.drew(0, 0, SCREEN_WIDTH - 1, SCREEN_BAND_HEIGHT - 1);
                else
                {
                    const float minX = std::min(std::min(p0.x, p1.x), p2.x), maxX = std::max(std::max(p0.x, p1.x), p2.x);
                    const float minY = std::min(std::min(p0.y, p1.y), p2.y), maxY = std::max(std::max(p0.y, p1.y), p2.y);
                    const float farZ = std::min(std::min(p0.z, p1.z), p2.z), nearZ = std::max(std::max(p0.z, p1.z), p2.z);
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

]=])
set(content "${before_face}${face}${after_face}")
blit3d_replace_once(content "            float bandTopF;\n" "            float bandTopF;\n            int32_t bandBottomBits;\n" "band bound")
blit3d_replace_once(content "            bandTop, bandBottom, bandTopF,\n            viewportWidth, viewportHalfWidth, viewportHalfHeight,\n            currentSubMesh,"
    "            bandTop, bandBottom, bandTopF,\n            ::sdk::triangle_setup_detail::float_bits(static_cast<float>(bandBottom)),\n            viewportWidth, viewportHalfWidth, viewportHalfHeight,\n            currentSubMesh," "band bound value")
blit3d_replace_once(content [=[        const float qScale = mesh->getQScale();

        const BakedProbeGrid]=] [=[        const float qScale = mesh->getQScale();

        // A chunk box nearer than this may have corners behind the near plane. The margin covers
        // rounding in world positions, which grows with their distance from the origin.
        const float frontDistance = 2.0f * nearClip +
                                    (fabsf(camPos.x) + fabsf(camPos.y) + fabsf(camPos.z)) * 1e-5f;

        const BakedProbeGrid]=] "front distance")
blit3d_replace_once(content "                    if (!ctx.testTriangles)\n" [=[                    // Record bounds are clamped to the screen, so touching its border may mean beyond it.
                    ctx.inFront = rec.nearEyeZ > frontDistance;
                    ctx.crossesBand = rec.minY <= bandTop || rec.maxY >= bandBottom - 1;
                    ctx.crossesSides = rec.minX <= 0 || rec.maxX >= SCREEN_WIDTH - 1;
                    if (!ctx.testTriangles)
]=] "chunk tests")

# Light, decode and measure each corner once per chunk and band instead of once per triangle. A
# corner costs up to two square roots and eight divides, and neighbouring triangles share most of them.
function(blit3d_replace_region variable begin end replacement label)
    set(content "${${variable}}")
    string(FIND "${content}" "${begin}" first)
    string(FIND "${content}" "${begin}" last REVERSE)
    if(first EQUAL -1 OR NOT first EQUAL last)
        message(FATAL_ERROR "Blit3D overlay patch: ${label} must start exactly once")
    endif()
    string(SUBSTRING "${content}" 0 ${first} before)
    string(SUBSTRING "${content}" ${first} -1 rest)
    string(FIND "${rest}" "${end}" length)
    if(length EQUAL -1)
        message(FATAL_ERROR "Blit3D overlay patch: ${label} has no end")
    endif()
    string(SUBSTRING "${rest}" ${length} -1 after)
    set(${variable} "${before}${replacement}${after}" PARENT_SCOPE)
endfunction()
blit3d_replace_once(content "        struct FaceDrawCtx\n" [=[        // Prepared corners of the current chunk in the current band, by position index. Chunk indices
        // are bytes, so the table never grows. A position whose faces disagree about the attribute or
        // the vertex colour keeps the latest pair: faces that share a pair are usually neighbours.
        struct CornerCache
        {
            Rasterizer::TexturedCorner corners[256];
            uint32_t keys[256];
            uint32_t filled[8];

            PIP3D_FORCE_INLINE void clear() noexcept { std::memset(filled, 0, sizeof(filled)); }
            PIP3D_FORCE_INLINE bool holds(uint32_t position, uint32_t key) const noexcept
            {
                return ((filled[position >> 5] >> (position & 31u)) & 1u) != 0 && keys[position] == key;
            }
            PIP3D_FORCE_INLINE void mark(uint32_t position, uint32_t key) noexcept
            {
                filled[position >> 5] |= 1u << (position & 31u);
                keys[position] = key;
            }
        };
        static BLIT3D_RENDER_LOCAL CornerCache g_corners;

        struct FaceDrawCtx
]=] "corner cache")
blit3d_replace_once(content "            bool inFront = false," "            CornerCache &corners = g_corners;\n            bool inFront = false," "corner cache reference")
blit3d_replace_once(content "        template <bool VertexColors>\n        PIP3D_HOT PIP3D_FORCE_INLINE static void drawMeshFace(" [=[        // Fills one cache entry. Out of line: Gouraud lighting is large and was expanded twelve times.
        PIP3D_NOINLINE_HOT static void prepareCorner(
            const FaceDrawCtx &ctx, const ProbeCache *probes, uint32_t position, uint32_t attribute,
            const uint8_t *rgb, const Vector3 &v, const Vector3 &p,
            float baseR, float baseG, float baseB) noexcept
        {
            Rasterizer::TexturedCorner &corner = ctx.corners.corners[position];
            const uint8_t *const attributes = ctx.attrBase + attribute * ctx.attrRecSize;
            corner.x = p.x;
            corner.y = p.y - ctx.bandTopF;
            corner.z = p.z;
            if (ctx.effectiveTextured)
            {
                const Vector3 &camPos = ctx.camPos, &camFwd = ctx.camFwd;
                // Affine mapping never reads the eye distance.
                corner.w = ctx.instance->affineTextureMapping()
                               ? 0.0f
                               : (v.x - camPos.x) * camFwd.x + (v.y - camPos.y) * camFwd.y + (v.z - camPos.z) * camFwd.z;
                if (ctx.mesh->hasUV())
                    ctx.mesh->attrUV(attributes, corner.u, corner.v);
                else
                    corner.u = corner.v = 0.0f;
            }
            if (ctx.effectiveMode != SHADING_GOURAUD)
            {
                corner.r = baseR;
                corner.g = baseG;
                corner.b = baseB;
                return;
            }
            if (rgb)
            {
                baseR *= kUnitColor.value[rgb[0]];
                baseG *= kUnitColor.value[rgb[1]];
                baseB *= kUnitColor.value[rgb[2]];
            }
            // SDK meshes always store normals.
            const Vector3 normal = likely(ctx.worldNormals) ? ctx.worldNormals[ctx.winNormBase + attribute]
                                                            : ctx.mesh->attrNormal(attributes);
            if (ctx.useProbes)
            {
                ProbeLightSample sample;
                if (probes)
                    probes->sample(ctx.winPosBase + position, sample);
                else
                    sampleProbe(ctx.instance, v, sample);
                probeShadeVertex(v, normal, ctx.camPos, ctx.localLights, ctx.localLightCount,
                                 baseR, baseG, baseB, sample, corner.r, corner.g, corner.b);
            }
            else
                Shading::calculateVertexLightingGouraud(v, normal, ctx.camPos, ctx.localLights, ctx.localLightCount,
                                                        baseR, baseG, baseB, corner.r, corner.g, corner.b);
        }

        template <bool VertexColors>
        PIP3D_HOT PIP3D_FORCE_INLINE static void drawMeshFace(]=] "corner preparation")
blit3d_replace_once(content "            if (partiallyClipped || (ctx.effectiveTextured && !ctx.instance->affineTextureMapping()) || ctx.lmActive ||\n"
    "            if (partiallyClipped || ctx.lmActive ||\n" "eye distances")
blit3d_replace_once(content "                       faceIdx >= ctx.mesh->subMeshFaceEnd(ctx.currentSubMesh))\n                    ++ctx.currentSubMesh;\n" [=[                       faceIdx >= ctx.mesh->subMeshFaceEnd(ctx.currentSubMesh))
                {
                    ++ctx.currentSubMesh;
                    // Cached light includes the previous submesh's colour.
                    ctx.corners.clear();
                }
]=] "submesh colour change")
blit3d_replace_region(content "            // Optional vertex colours, RGB8 per face corner in source face order."
    "            if (ctx.effectiveTextured)\n" [=[            // Optional vertex colours, RGB8 per face corner in source face order. Gouraud shading lights
            // each corner's colour times the material colour and the rasterizer interpolates the result;
            // every other path uses the corner average once per face. Per-pixel work is unchanged.
            const uint8_t *cornerRgb = nullptr;
            if constexpr (VertexColors)
            {
                const uint8_t *corner = ctx.instance->cornerColors() + static_cast<size_t>(faceIdx) * 9u;
                if (ctx.effectiveMode == SHADING_GOURAUD && !ctx.lmActive)
                    cornerRgb = corner;
                else
                {
                    // Rounded integer average: three equal corners keep exactly their own colour.
                    faceR *= kUnitColor.value[(corner[0] + corner[3] + corner[6] + 1u) / 3u];
                    faceG *= kUnitColor.value[(corner[1] + corner[4] + corner[7] + 1u) / 3u];
                    faceB *= kUnitColor.value[(corner[2] + corner[5] + corner[8] + 1u) / 3u];
                }
            }

            // The prepared corner k of this face. Two corners share an entry only when they share a
            // position, and such a face has no area.
            const auto preparedCorner = [&](uint32_t k, const Vector3 &v, const Vector3 &p) -> Rasterizer::TexturedCorner &
            {
                const uint32_t position = frec[k], attribute = frec[3 + k];
                const uint8_t *rgb = nullptr;
                uint32_t key = attribute;
                if constexpr (VertexColors)
                    if (cornerRgb)
                    {
                        rgb = cornerRgb + k * 3u;
                        key |= static_cast<uint32_t>(rgb[0]) << 8 | static_cast<uint32_t>(rgb[1]) << 16 |
                               static_cast<uint32_t>(rgb[2]) << 24;
                    }
                if (!ctx.corners.holds(position, key))
                {
                    ctx.corners.mark(position, key);
                    prepareCorner(ctx, probes, position, attribute, rgb, v, p, faceR, faceG, faceB);
                }
                return ctx.corners.corners[position];
            };

]=] "corner colours")
blit3d_replace_once(content "            if (ctx.effectiveTextured)\n            {\n                float tu0, tv0, tu1, tv1, tu2, tv2;\n"
    "            if (ctx.effectiveTextured)\n            {\n                if (ctx.lmActive)\n                {\n                float tu0, tv0, tu1, tv1, tu2, tv2;\n" "lightmap coordinates")
blit3d_replace_once(content "                if (ctx.lmActive)\n                {\n                    float mu0, mv0, mu1, mv1, mu2, mv2;\n"
    "                    float mu0, mv0, mu1, mv1, mu2, mv2;\n" "lightmap branch")
blit3d_replace_region(content "                float lr0 = 0.0f, lg0 = 0.0f, lb0 = 0.0f;
                float lr1 = 0.0f, lg1 = 0.0f, lb1 = 0.0f;
                float lr2 = 0.0f, lg2 = 0.0f, lb2 = 0.0f;

                if (ctx.effectiveMode == SHADING_UNLIT)"
    "            if (ctx.lmActive)\n            {\n                float mu0," [=[                const bool faceLit = ctx.effectiveMode != SHADING_UNLIT && ctx.effectiveMode != SHADING_GOURAUD;
                float litR = faceR, litG = faceG, litB = faceB;
                if (faceLit)
                {
                    float prFaceR = faceR, prFaceG = faceG, prFaceB = faceB;
                    const Light *prLights = ctx.localLights;
                    Light prMod[4];
                    if (ctx.useProbes)
                    {
                        Vector3 cen = (v0 + v1 + v2) * (1.0f / 3.0f);
                        ProbeLightSample ps;
                        sampleProbe(ctx.instance, cen, ps);
                        probeScaleLights(prMod, ctx.localLights, ctx.localLightCount, ps);
                        prLights = prMod;
                        probeShadeFace(prFaceR, prFaceG, prFaceB, faceR, faceG, faceB, ps);
                    }
                    Shading::calculateFaceLighting(
                        v0, v1, v2, camPos,
                        prLights, ctx.localLightCount,
                        prFaceR, prFaceG, prFaceB,
                        litR, litG, litB);
                }
                // One colour for the whole face replaces whatever the last face left in the entry.
                const bool oneColor = faceLit || (VertexColors && ctx.effectiveMode == SHADING_UNLIT);
                const auto texturedCorner = [&](uint32_t k, const Vector3 &v, const Vector3 &p) -> const Rasterizer::TexturedCorner &
                {
                    Rasterizer::TexturedCorner &corner = preparedCorner(k, v, p);
                    if (oneColor)
                    {
                        corner.r = litR;
                        corner.g = litG;
                        corner.b = litB;
                    }
                    return corner;
                };

                bool drew = false;
                if (!partiallyClipped)
                {
                    drew = Rasterizer::fillTriangleTextured(
                        texturedCorner(0, v0, p0), texturedCorner(1, v1, p1), texturedCorner(2, v2, p2),
                        *ctx.meshTexture,
                        ctx.frameBuffer,
                        ctx.zBuffer,
                        ctx.fbConfig, ctx.instance->affineTextureMapping(), ctx.instance->pixelArtSampling());
                }
                else
                {
                    const auto clipCorner = [&](uint32_t k, const Vector3 &v, const Vector3 &p, float d) -> MeshRenderer::ClipVertLM
                    {
                        const Rasterizer::TexturedCorner &corner = texturedCorner(k, v, p);
                        return {v, corner.u, corner.v, d, corner.r, corner.g, corner.b};
                    };
                    const MeshRenderer::ClipVertLM cv[3] = {
                        clipCorner(0, v0, p0, d0), clipCorner(1, v1, p1, d1), clipCorner(2, v2, p2, d2)};
                    drew = MeshRenderer::clipAndDrawNear(cv, ctx.nearClip, ctx.viewport, ctx.viewProjMatrix, ctx.framebuffer,
                                                         [&](const Vector3 *proj, const MeshRenderer::ClipVertLM *cvp, int a, int b, int c) -> bool
                                                         {
                                                             const auto corner = [&](int i) -> Rasterizer::TexturedCorner
                                                             {
                                                                 return {proj[i].x, proj[i].y - ctx.bandTopF, proj[i].z, cvp[i].d,
                                                                         cvp[i].lr, cvp[i].lg, cvp[i].lb, cvp[i].u, cvp[i].v};
                                                             };
                                                             return Rasterizer::fillTriangleTextured(
                                                                 corner(a), corner(b), corner(c),
                                                                 *ctx.meshTexture, ctx.frameBuffer, ctx.zBuffer, ctx.fbConfig,
                                                                 ctx.instance->affineTextureMapping(), ctx.instance->pixelArtSampling());
                                                         });
                }
                if (unlikely(!drew))
                    ++ctx.statsCulled;
                return;
            }

]=] "textured face")
blit3d_replace_region(content "            case SHADING_GOURAUD:\n            {\n                Vector3 n0, n1, n2;"
    "                bool drew = false;\n                if (likely(!partiallyClipped))\n                {\n                    drew = MeshRenderer::drawTriangle3D_Smooth_Preprojected(" [=[            case SHADING_GOURAUD:
            {
                // Copies: a clipped face may use one entry for two corners with different colours.
                const Rasterizer::TexturedCorner &c0 = preparedCorner(0, v0, p0);
                const float lr0 = c0.r, lg0 = c0.g, lb0 = c0.b;
                const Rasterizer::TexturedCorner &c1 = preparedCorner(1, v1, p1);
                const float lr1 = c1.r, lg1 = c1.g, lb1 = c1.b;
                const Rasterizer::TexturedCorner &c2 = preparedCorner(2, v2, p2);
                const float lr2 = c2.r, lg2 = c2.g, lb2 = c2.b;

]=] "smooth face")
blit3d_replace_once(content "                currentSubMesh = 0;\n" "                currentSubMesh = 0;\n                ctx.corners.clear();\n" "chunk start")
file(WRITE "${blit3d_mesh_pipeline}" "${content}")
