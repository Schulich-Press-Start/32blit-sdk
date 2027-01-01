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

# Hand corners over in the layout the rasterizer sorts, instead of as 24 stack arguments.
set(blit3d_mesh_pipeline "${blit3d_patched_include}/Rendering/Pipeline/Pipeline.cpp")
file(READ "${blit3d_mesh_pipeline}" content)
blit3d_replace_once(content [=[                    drew = Rasterizer::fillTriangleTextured(
                        p0.x, p0.y - ctx.bandTopF, p0.z,
                        p1.x, p1.y - ctx.bandTopF, p1.z,
                        p2.x, p2.y - ctx.bandTopF, p2.z,
                        tu0, tv0,
                        tu1, tv1,
                        tu2, tv2,
                        d0, d1, d2,
                        lr0, lg0, lb0,
                        lr1, lg1, lb1,
                        lr2, lg2, lb2,
                        *ctx.meshTexture,]=] [=[                    const Rasterizer::TexturedCorner corners[3] = {
                        {p0.x, p0.y - ctx.bandTopF, p0.z, d0, lr0, lg0, lb0, tu0, tv0},
                        {p1.x, p1.y - ctx.bandTopF, p1.z, d1, lr1, lg1, lb1, tu1, tv1},
                        {p2.x, p2.y - ctx.bandTopF, p2.z, d2, lr2, lg2, lb2, tu2, tv2}};
                    drew = Rasterizer::fillTriangleTextured(
                        corners[0], corners[1], corners[2],
                        *ctx.meshTexture,]=] "mesh corners")
blit3d_replace_once(content [=[                                                             return Rasterizer::fillTriangleTextured(
                                                                 proj[a].x, proj[a].y - ctx.bandTopF, proj[a].z,
                                                                 proj[b].x, proj[b].y - ctx.bandTopF, proj[b].z,
                                                                 proj[c].x, proj[c].y - ctx.bandTopF, proj[c].z,
                                                                 cvp[a].u, cvp[a].v,
                                                                 cvp[b].u, cvp[b].v,
                                                                 cvp[c].u, cvp[c].v,
                                                                 cvp[a].d, cvp[b].d, cvp[c].d,
                                                                 cvp[a].lr, cvp[a].lg, cvp[a].lb,
                                                                 cvp[b].lr, cvp[b].lg, cvp[b].lb,
                                                                 cvp[c].lr, cvp[c].lg, cvp[c].lb,
                                                                 *ctx.meshTexture,]=] [=[                                                             const auto corner = [&](int i) -> Rasterizer::TexturedCorner
                                                             {
                                                                 return {proj[i].x, proj[i].y - ctx.bandTopF, proj[i].z, cvp[i].d,
                                                                         cvp[i].lr, cvp[i].lg, cvp[i].lb, cvp[i].u, cvp[i].v};
                                                             };
                                                             return Rasterizer::fillTriangleTextured(
                                                                 corner(a), corner(b), corner(c),
                                                                 *ctx.meshTexture,]=] "clipped corners")
file(WRITE "${blit3d_mesh_pipeline}" "${content}")
