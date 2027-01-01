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

# The level only replaces the texture that the setup below reads, so the spans stay as they are. A
# triangle that spans levels is drawn once per level by the same code, each row cut to the pixels of
# that level. A second copy of the spans with a choice in their loops crowded the instruction cache,
# which slowed down surfaces that never leave level 0 as well.
blit3d_replace_once(content "            const Texture &tex, uint16_t *frameBuffer, ZBuffer *zBuffer, const DisplayConfig &config) noexcept
        {
            namespace setup = ::sdk::triangle_setup_detail;
" "            const Texture &tex, uint16_t *frameBuffer, ZBuffer *zBuffer, const DisplayConfig &config,
            const ::sdk::texture_level_detail::Part *part = nullptr) noexcept
        {
            namespace setup = ::sdk::triangle_setup_detail;
" "level part")
blit3d_replace_once(content "            const float texW = tex.widthFlt();\n            const float texH = tex.heightFlt();\n" [=[            namespace levels = ::sdk::texture_level_detail;
            levels::Level whole;
            const levels::Level *level = tex.levels;
            if (unlikely(!level))
            {
                whole = {tex.data, tex.coverage, tex.shiftU, tex.maskU(), tex.maskV(), tex.widthFlt(), tex.heightFlt()};
                level = &whole;
            }
            else if (unlikely(part != nullptr))
                level = part->level;
            else if (tex.levelCount > 1)
            {
                // Texels per pixel, averaged over the triangle. On a small one that decides alone; most
                // triangles are small, so this path avoids their depths.
                const float texels = fabsf(((u0 - u2) * (v1 - v2) - (u1 - u2) * (v0 - v2)) * invDet) * level->width * level->height;
                if (Affine || setup::float_bits(fabsf(det)) < setup::float_bits(levels::smallest_split))
                {
                    const int32_t size = setup::float_bits(texels);
                    if (size >= levels::first_smaller)
                        level += levels::whole_level(size, tex.levelCount);
                }
                else
                {
                    const levels::Choice choice(texels * z0 * z1 * z2, tex.levelCount, levels::level_offset);
                    // Depths are positive, so their bits order them without VFP comparisons.
                    const int32_t d0 = setup::float_bits(z0), d1 = setup::float_bits(z1), d2 = setup::float_bits(z2);
                    const int farthest = choice.at_bits(std::min(std::min(d0, d1), d2), levels::row_dither(3));
                    if (farthest > 0)
                    {
                        const int nearest = choice.at_bits(std::max(std::max(d0, d1), d2));
                        if (nearest != farthest)
                        {
                            for (int index = nearest; index <= farthest; ++index)
                            {
                                const levels::Part piece = levels::part_of(choice, level, index, nearest, farthest, {x2, y2, z2, dz_dx, dz_dy});
                                fillTexturedCorners<Affine, PixelArt>(c0, c1, c2, tex, frameBuffer, zBuffer, config, &piece);
                            }
                            return true;
                        }
                        level += nearest;
                    }
                }
            }
            const float texW = level->width;
            const float texH = level->height;
]=] "level choice")
blit3d_replace_once(content "            const uint16_t *const __restrict__ texData = tex.data;
            const uint32_t texShiftU = tex.shiftU;
            const uint32_t texMaskU = tex.maskU();
            const uint32_t texMaskV = tex.maskV();
" "            const uint16_t *const __restrict__ texData = level->texels;
            const uint8_t *const texCoverage = level->coverage;
            const uint32_t texShiftU = level->shift;
            const uint32_t texMaskU = level->mask_u;
            const uint32_t texMaskV = level->mask_v;
" "sampled level")
blit3d_replace_once(content "{flatRw,flatGw,flatBw},mapping,tex.coverage);
                            else" "{flatRw,flatGw,flatBw},mapping,texCoverage);
                            else" "cutout span")
blit3d_replace_once(content "                                texture,{flatRw,flatGw,flatBw},mapping,tex.coverage);"
    "                                texture,{flatRw,flatGw,flatBw},mapping,texCoverage);" "linear cutout coverage")
blit3d_replace_once(content "footprintU, footprintV, Cutout ? tex.coverage : nullptr);" "footprintU, footprintV, Cutout ? texCoverage : nullptr);" "filtered coverage")
string(REPLACE "Cutout ? tex.coverage[index] : uint8_t(255)" "Cutout ? texCoverage[index] : uint8_t(255)" content "${content}")
blit3d_replace_once(content "                                              {
                                                  drawSpanSubdivided.template" "                                              {
                                                  if (unlikely(part != nullptr))
                                                      part->clip(y, y + g_bandOffsetY, x_start, x_end);
                                                  drawSpanSubdivided.template" "level rows")
file(WRITE "${blit3d_textured_raster}" "${content}")
