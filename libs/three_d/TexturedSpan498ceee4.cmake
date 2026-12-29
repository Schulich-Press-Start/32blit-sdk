# Pip3D 498ceee4 patch: upstream picks flat or gradient span arithmetic per span and builds unused mip tables.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# One shared span body for ordinary base textures and for the full mip/fog
# path. Dispatch once per triangle; flat and gradient lighting retain the
# same interpolation, rounding, sampling and depth operations.
function(blit3d_specialize_textured_span blit3d_textured output_variable)
string(SHA256 blit3d_textured_hash "${blit3d_textured}")
if(NOT blit3d_textured_hash STREQUAL "3f57db083e990a5b7b5a14da452a2d405403046007b124593e5f406564b9a613")
    message(FATAL_ERROR "Blit3D span specialization requires pinned raster-safe Textured.hpp; found SHA256=${blit3d_textured_hash}")
endif()

# Do not build or look up unused mip tables for native SDK textures.
string(REPLACE [=[            const detail::MipTable &mip = detail::getMipTables(tex);
            const uint32_t *const mipOffsets = mip.offsets;
            const uint8_t *const mipShiftUArr = mip.shiftU;
            const uint8_t *const mipShiftVArr = mip.shiftV;]=]
[=[            const detail::MipTable *mip = hasMipmaps ? &detail::getMipTables(tex) : nullptr;
            const uint32_t *const mipOffsets = mip ? mip->offsets : nullptr;
            const uint8_t *const mipShiftUArr = mip ? mip->shiftU : nullptr;
            const uint8_t *const mipShiftVArr = mip ? mip->shiftV : nullptr;]=]
blit3d_textured "${blit3d_textured}")
string(REPLACE
    "auto drawSpanSubdivided = [&](int y, int16_t x_start, int16_t x_end)"
    "auto drawSpanSubdivided = [&]<bool Simple>(int y, int16_t x_start, int16_t x_end)"
    blit3d_textured "${blit3d_textured}")
string(REPLACE "                    if (hasMipmaps)"
    "                    if (!Simple && hasMipmaps)" blit3d_textured "${blit3d_textured}")
string(REPLACE "                        if (likely(!chunkDither))"
    "                        if (Simple || likely(!chunkDither))" blit3d_textured "${blit3d_textured}")
string(REPLACE "                                if (fogEnabled)"
    "                                if (!Simple && fogEnabled)" blit3d_textured "${blit3d_textured}")


set(blit3d_textured_rows [=[            detail::rasterizeTriangleRows(runTop, clampStartY_top, endTopExclusive,
                                          runBottom, clampStartY_bottom, endBottomExclusive,
                                          x0, y0, x1, y1, x2, y2, width,
                                          [&](int y, int16_t x_start, int16_t x_end)
                                          {
                                              drawSpanSubdivided(y, x_start, x_end);
                                          });]=])
set(blit3d_textured_dispatch [=[            auto drawRows = [&]<bool Simple>()
            {
                detail::rasterizeTriangleRows(runTop, clampStartY_top, endTopExclusive,
                                              runBottom, clampStartY_bottom, endBottomExclusive,
                                              x0, y0, x1, y1, x2, y2, width,
                                              [&](int y, int16_t x_start, int16_t x_end)
                                              {
                                                  drawSpanSubdivided.template operator()<Simple>(y, x_start, x_end);
                                              });
            };
            if (!hasMipmaps && !fogEnabled)
                drawRows.template operator()<true>();
            else
                drawRows.template operator()<false>();]=])
string(REPLACE "${blit3d_textured_rows}" "${blit3d_textured_dispatch}"
    blit3d_textured "${blit3d_textured}")
string(SHA256 blit3d_textured_hash "${blit3d_textured}")
if(NOT blit3d_textured_hash STREQUAL "07c3efe8e547177ffffb6f4cf7e5df702e1d146fdc72eac480f7a86a184d4928")
    message(FATAL_ERROR "Blit3D span specialization output differs from its versioned patch; found SHA256=${blit3d_textured_hash}")
endif()

# Keep one span body, but select flat/gradient arithmetic once per triangle.
string(FIND "${blit3d_textured}" "            auto drawSpanSubdivided =" span_start)
string(FIND "${blit3d_textured}" "            auto drawRows =" span_end)
math(EXPR span_length "${span_end} - ${span_start}")
string(SUBSTRING "${blit3d_textured}" 0 ${span_start} span_prefix)
string(SUBSTRING "${blit3d_textured}" ${span_start} ${span_length} span_body)
string(SUBSTRING "${blit3d_textured}" ${span_end} -1 span_suffix)
string(REPLACE "<bool Simple>" "<bool Simple, bool Flat>" span_body "${span_body}")
string(REPLACE "if (!flatLight)" "if constexpr (!Flat)" span_body "${span_body}")
string(REPLACE "if (flatLight)" "if constexpr (Flat)" span_body "${span_body}")
set(blit3d_textured "${span_prefix}${span_body}${span_suffix}")
string(REPLACE "auto drawRows = [&]<bool Simple>()" "auto drawRows = [&]<bool Simple, bool Flat>()" blit3d_textured "${blit3d_textured}")
string(REPLACE "operator()<Simple>(y, x_start, x_end)" "operator()<Simple, Flat>(y, x_start, x_end)" blit3d_textured "${blit3d_textured}")
string(REPLACE [=[            if (!hasMipmaps && !fogEnabled)
                drawRows.template operator()<true>();
            else
                drawRows.template operator()<false>();]=]
[=[            if (!hasMipmaps && !fogEnabled)
            {
                if (flatLight) drawRows.template operator()<true, true>();
                else drawRows.template operator()<true, false>();
            }
            else
            {
                if (flatLight) drawRows.template operator()<false, true>();
                else drawRows.template operator()<false, false>();
            }]=] blit3d_textured "${blit3d_textured}")
string(SHA256 blit3d_textured_hash "${blit3d_textured}")
if(NOT blit3d_textured_hash STREQUAL "d8c237030ddd02c50357c5830821d2e29afaed27806cec9e35a56d3991eb1649")
    message(FATAL_ERROR "Blit3D flat/gradient span specialization differs from its versioned patch; found SHA256=${blit3d_textured_hash}")
endif()
set(${output_variable} "${blit3d_textured}" PARENT_SCOPE)
endfunction()
