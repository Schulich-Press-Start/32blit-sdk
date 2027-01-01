# Pip3D 498ceee4 patch: upstream picks mip levels per chunk from four divided UV derivatives, blends
# them per pixel, and only in its general path, which the fast span kernels never take.
# When the Pip3D pin changes, re-derive every block below; each must match exactly once.
# Include after TriangleSetup. Textures without `levels` keep the previous code path and pixels.
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/texture_levels.hpp"
    "${blit3d_patched_include}/BlitTextureLevels.hpp" COPYONLY)

set(blit3d_texture_resource "${blit3d_patched_include}/Rendering/Resources/Texture.hpp")
file(READ "${blit3d_texture_resource}" content)
blit3d_replace_once(content "#include <cstdint>\n" "#include <cstdint>\n\n#include \"BlitTextureLevels.hpp\"\n" "texture include")
blit3d_replace_once(content "        const uint8_t *coverage = nullptr;\n" [=[        const uint8_t *coverage = nullptr;
        // The texture and its smaller copies, or null to always sample the texture itself.
        const ::sdk::texture_level_detail::Level *levels = nullptr;
        uint8_t levelCount = 0;
]=] "texture levels")
file(WRITE "${blit3d_texture_resource}" "${content}")

set(blit3d_textured_raster "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Textured.hpp")
file(READ "${blit3d_textured_raster}" content)

# One level for the whole triangle is the common case: it only replaces the texture the setup below
# reads. A triangle that spans levels keeps level 0 here and scales its planes where a span needs it.
# A level also carries its size as floats, which costs less than deriving it from the texture.
blit3d_replace_once(content "            const float texW = tex.widthFlt();\n            const float texH = tex.heightFlt();\n" [=[            namespace levels = ::sdk::texture_level_detail;
            levels::Level whole;
            const levels::Level *const allLevels = tex.levels;
            const levels::Level *level = allLevels;
            levels::Choice choice;
            bool levelVaries = false;
            if (unlikely(!level))
            {
                whole = {tex.data, tex.coverage, tex.shiftU, tex.maskU(), tex.maskV(), 1.0f, tex.widthFlt(), tex.heightFlt()};
                level = &whole;
            }
            else if (tex.levelCount > 1)
            {
                const float area = fabsf(((u0 - u2) * (v1 - v2) - (u1 - u2) * (v0 - v2)) * invDet) * level->width * level->height;
                choice = levels::Choice(Affine ? area : area * z0 * z1 * z2, tex.levelCount, levels::level_offset);
                // Depths are positive, so their bits order them without VFP comparisons.
                const int32_t d0 = setup::float_bits(c0->z), d1 = setup::float_bits(c1->z), d2 = setup::float_bits(c2->z);
                const int nearest = Affine ? choice.at(1.0f) : choice.at_bits(std::max(std::max(d0, d1), d2));
                levelVaries = !Affine && nearest != choice.at_bits(std::min(std::min(d0, d1), d2), levels::row_dither(3));
                if (!levelVaries)
                    level += nearest;
            }
            const float texW = level->width;
            const float texH = level->height;
]=] "level choice")
blit3d_replace_once(content "            const uint16_t *const __restrict__ texData = tex.data;
            const uint32_t texShiftU = tex.shiftU;
            const uint32_t texMaskU = tex.maskU();
            const uint32_t texMaskV = tex.maskV();
" "            const uint16_t *const __restrict__ texData = level->texels;
            const uint32_t texShiftU = level->shift;
            const uint32_t texMaskU = level->mask_u;
            const uint32_t texMaskV = level->mask_v;
" "sampled level")

# A row of constant depth has one level. Other spans look once per chunk of at most 16 pixels, where
# they already restart depth and light. Scaling the planes by a power of two is exact, so the
# unchanged span kernels sample the smaller copy at the same surface points. Triangles that span
# levels get their own expansion of the span, so the common ones pay nothing per row.
blit3d_replace_once(content "[=]<bool Simple, bool Flat, bool Cutout = false>(int y, int16_t x_start, int16_t x_end)"
    "[=]<bool Simple, bool Flat, bool Cutout, bool Varies>(int y, int16_t x_start, int16_t x_end)" "span variants")
blit3d_replace_once(content "                const float z_dy_term = z2 + dy_factor * dz_dy;\n" [=[                const float z_dy_term = z2 + dy_factor * dz_dy;
                levels::Level sampled{texData, level->coverage, texShiftU, texMaskU, texMaskV, 1.0f, 0.0f, 0.0f};
                float duDx = du_over_z_dx, dvDx = dv_over_z_dx, duDy = du_over_z_dy, dvDy = dv_over_z_dy;
                float sameU = tu0, sameV = tv0;
                const auto levelAt = [&](float depth) { return choice.at(depth, levels::row_dither(y + g_bandOffsetY)); };
                const auto take = [&](const levels::Level &wanted)
                {
                    sampled = wanted;
                    duDx = du_over_z_dx * wanted.scale, dvDx = dv_over_z_dx * wanted.scale;
                    duDy = du_over_z_dy * wanted.scale, dvDy = dv_over_z_dy * wanted.scale;
                    sameU = tu0 * wanted.scale, sameV = tv0 * wanted.scale;
                };
]=] "span level")
blit3d_replace_once(content "                    int16_t cur_x = x_start;
                    const size_t index = static_cast<size_t>(y) * width + cur_x;
                    uint16_t *depth = zbBase + index;
" "                    float uq = row_uq, vq = row_vq;
                    int16_t cur_x = x_start;
                    const size_t index = static_cast<size_t>(y) * width + cur_x;
                    uint16_t *depth = zbBase + index;
" "span planes")
blit3d_replace_once(content "                        int32_t r = 0, g = 0, b = 0;
                        if constexpr (!Flat)
" "                        if constexpr (Varies)
                        if (levelVaries)
                        {
                            const levels::Level &wanted = allLevels[levelAt(z_scaled_start + static_cast<float>(step) * 0.5f * dz_dx)];
                            if (wanted.texels != sampled.texels)
                            {
                                take(wanted);
                                uq = row_uq * wanted.scale;
                                vq = row_vq * wanted.scale;
                            }
                        }
                        int32_t r = 0, g = 0, b = 0;
                        if constexpr (!Flat)
" "chunk level")
blit3d_replace_once(content "                                row_q,row_uq,row_vq,dq_dx,du_over_z_dx,dv_over_z_dx,dq_dy,du_over_z_dy,dv_over_z_dy,
                                x2,cur_x,texData,texMaskU,texMaskV,constantU,constantV,tu0,tv0};
                            sdk::mapped_span_detail::draw_scalar_with_addresses<Flat>(depth,pixels,step,state,steps,
                                {texData,texShiftU,texMaskU,texMaskV},{flatRw,flatGw,flatBw},mapping);
" "                                row_q,uq,vq,dq_dx,duDx,dvDx,dq_dy,duDy,dvDy,
                                x2,cur_x,sampled.texels,sampled.mask_u,sampled.mask_v,constantU,constantV,sameU,sameV};
                            sdk::mapped_span_detail::draw_scalar_with_addresses<Flat>(depth,pixels,step,state,steps,
                                {sampled.texels,sampled.shift,sampled.mask_u,sampled.mask_v},{flatRw,flatGw,flatBw},mapping);
" "filtered span")
blit3d_replace_once(content "                                row_q,row_uq,row_vq,dq_dx,du_over_z_dx,dv_over_z_dx,x2,cur_x,
                                texShiftU,texMaskU,texMaskV,constantU,constantV,tu0,tv0};
" "                                row_q,uq,vq,dq_dx,duDx,dvDx,x2,cur_x,
                                sampled.shift,sampled.mask_u,sampled.mask_v,constantU,constantV,sameU,sameV};
" "nearest span")
blit3d_replace_once(content "                                    {texData,texShiftU,texMaskU,texMaskV},{flatRw,flatGw,flatBw},mapping,tex.coverage);
" "                                    {sampled.texels,sampled.shift,sampled.mask_u,sampled.mask_v},{flatRw,flatGw,flatBw},mapping,sampled.coverage);
" "cutout span")
blit3d_replace_once(content "                                sdk::mapped_span_detail::draw_with_addresses<Flat>(depth,pixels,step,state,steps,
                                {texData,texShiftU,texMaskU,texMaskV},{flatRw,flatGw,flatBw},mapping);
" "                                sdk::mapped_span_detail::draw_with_addresses<Flat>(depth,pixels,step,state,steps,
                                {sampled.texels,sampled.shift,sampled.mask_u,sampled.mask_v},{flatRw,flatGw,flatBw},mapping);
" "opaque span")

# Linear rows: constant depth, affine mapping, and the general path's chunks.
blit3d_replace_once(content "                float w_start = Affine ? 1.0f : FastMath::fastReciprocal(q);
                float u = constantU ? tu0 : u_over_z * w_start;
                float v = constantV ? tv0 : v_over_z * w_start;
" "                if constexpr (Varies && Simple && !PixelArt)
                if (levelVaries)
                {
                    const levels::Level &wanted = allLevels[levelAt(z_dy_term + (static_cast<float>(x_start) + 0.5f - x2) * dz_dx)];
                    take(wanted);
                    u_over_z *= wanted.scale;
                    v_over_z *= wanted.scale;
                }
                float w_start = Affine ? 1.0f : FastMath::fastReciprocal(q);
                const float periodU = static_cast<float>(sampled.mask_u + 1u), periodV = static_cast<float>(sampled.mask_v + 1u);
                float u = constantU ? sameU : u_over_z * w_start;
                float v = constantV ? sameV : v_over_z * w_start;
" "linear row level")
foreach(pair IN ITEMS "next_u_over_z = u_over_z + step * du_over_z_dx|next_u_over_z = u_over_z + step * duDx"
        "next_v_over_z = v_over_z + step * dv_over_z_dx|next_v_over_z = v_over_z + step * dvDx"
        "next_u = constantU ? tu0 :|next_u = constantU ? sameU :" "next_v = constantV ? tv0 :|next_v = constantV ? sameV :"
        "du = Affine ? du_over_z_dx :|du = Affine ? duDx :" "dv = Affine ? dv_over_z_dx :|dv = Affine ? dvDx :"
        "fixed_coordinate(u, texW)|fixed_coordinate(u, periodU)" "fixed_coordinate(v, texH)|fixed_coordinate(v, periodV)"
        "fixed_step(du, texW)|fixed_step(du, periodU)" "fixed_step(dv, texH)|fixed_step(dv, periodV)")
    string(REPLACE "|" ";" pair "${pair}")
    list(GET pair 0 before)
    list(GET pair 1 after)
    blit3d_replace_once(content "${before}" "${after}" "linear row ${before}")
endforeach()
blit3d_replace_once(content "                    const float z_scaled_start = z_dy_term + (static_cast<float>(cur_x) + 0.5f - x2) * dz_dx;
                    int32_t z_val" "                    const float z_scaled_start = z_dy_term + (static_cast<float>(cur_x) + 0.5f - x2) * dz_dx;
                    const uint8_t *chunkCoverage = sampled.coverage;
                    // Texels fetched one by one scale their own coordinates.
                    if constexpr (Varies && (!Simple || PixelArt))
                    if (levelVaries)
                    {
                        const int wanted = levelAt(z_scaled_start + static_cast<float>(step) * 0.5f * dz_dx);
                        const levels::Level &smaller = allLevels[wanted];
                        chunkTexData = smaller.texels;
                        chunkTexShift = smaller.shift;
                        chunkTexMaskU = smaller.mask_u;
                        chunkTexMaskV = smaller.mask_v;
                        chunkCoverage = smaller.coverage;
                        chunkUVShift = wanted;
                    }
                    int32_t z_val" "fetched level")
blit3d_replace_once(content "footprintU, footprintV, Cutout ? tex.coverage : nullptr);" "footprintU, footprintV, Cutout ? chunkCoverage : nullptr);" "filtered coverage")
string(REPLACE "Cutout ? tex.coverage[index] : uint8_t(255)" "Cutout ? chunkCoverage[index] : uint8_t(255)" content "${content}")
blit3d_replace_once(content "const sdk::textured_span_detail::Texture texture{texData, texShiftU, texMaskU, texMaskV};"
    "const sdk::textured_span_detail::Texture texture{sampled.texels, sampled.shift, sampled.mask_u, sampled.mask_v};" "linear cutout texture")
blit3d_replace_once(content "                                texture,{flatRw,flatGw,flatBw},mapping,tex.coverage);"
    "                                texture,{flatRw,flatGw,flatBw},mapping,sampled.coverage);" "linear cutout coverage")
blit3d_replace_once(content "                                {texData, texShiftU, texMaskU, texMaskV}, {flatRw, flatGw, flatBw});"
    "                                {sampled.texels, sampled.shift, sampled.mask_u, sampled.mask_v}, {flatRw, flatGw, flatBw});" "linear span")
# MSVC compiles the span right only once per rasterizer: with a second expansion it took the
# unfiltered branch for PixelArt triangles and drew them in one colour. There the varying expansion
# serves every perspective triangle, which is why it tests levelVaries again.
blit3d_replace_once(content "            auto drawRows = [&]<bool Simple, bool Flat, bool Cutout = false>() BLIT3D_INLINE_LAMBDA
            {
                ::sdk::raster_detail::rasterize_rows(" "            const auto eachRow = [&](auto &&span) BLIT3D_INLINE_LAMBDA
            {
                ::sdk::raster_detail::rasterize_rows(" "row walk")
blit3d_replace_once(content "                                              [&](int y, int16_t x_start, int16_t x_end) BLIT3D_INLINE_LAMBDA
                                              {
                                                  drawSpanSubdivided.template operator()<Simple, Flat, Cutout>(y, x_start, x_end);
                                              });
            };
" "                                              span);
            };
            auto drawRows = [&]<bool Simple, bool Flat, bool Cutout = false>() BLIT3D_INLINE_LAMBDA
            {
                // Affine coordinates are linear on screen, so one level fits the whole triangle.
#if defined(_MSC_VER)
                eachRow([&](int y, int16_t x_start, int16_t x_end)
                        { drawSpanSubdivided.template operator()<Simple, Flat, Cutout, !Affine>(y, x_start, x_end); });
#else
                if constexpr (!Affine)
                {
                    if (levelVaries)
                    {
                        eachRow([&](int y, int16_t x_start, int16_t x_end) BLIT3D_INLINE_LAMBDA
                                { drawSpanSubdivided.template operator()<Simple, Flat, Cutout, true>(y, x_start, x_end); });
                        return;
                    }
                }
                eachRow([&](int y, int16_t x_start, int16_t x_end) BLIT3D_INLINE_LAMBDA
                        { drawSpanSubdivided.template operator()<Simple, Flat, Cutout, false>(y, x_start, x_end); });
#endif
            };
" "row variant choice")
file(WRITE "${blit3d_textured_raster}" "${content}")
