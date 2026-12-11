# Pip3D 498ceee4 patch: upstream span loops are slow and pun packed pointers unsafely.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Connect the independently tested span kernels to the pinned real rasterizer.
# Compose after MeshFilter; vendor checkouts remain untouched. Preserve the
# original float setup/subdivision and the general mip/fog/PixelArt fallback.
function(blit3d_adapt_raster_spans relative expected_hash output_hash)
    set(source "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/${relative}")
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 actual_hash "${content}")
    if(NOT actual_hash STREQUAL expected_hash)
        message(FATAL_ERROR "Blit3D span integration requires pinned ${relative}; normalized SHA256=${actual_hash}")
    endif()
    if(relative STREQUAL "Textured.hpp")
        string(FIND "${content}" [=[                    {
                        const int32_t lrs = lr_step, lgs = lg_step, lbs = lb_step;]=] begin)
        string(SUBSTRING "${content}" 0 ${begin} prefix)
        string(SUBSTRING "${content}" ${begin} -1 suffix)
        string(CONCAT content "${prefix}" [=[                    if constexpr (Simple && !PixelArt)
                    {
                        sdk::textured_span_detail::State state{z_val, u_fixed, v_fixed, lr_cur, lg_cur, lb_cur};
                        const sdk::textured_span_detail::Steps steps{z_step, du_fixed, dv_fixed, lr_step, lg_step, lb_step};
                        uint16_t *depth = zb, *pixels = fb;
                        sdk::textured_span_detail::draw_selected<Flat>(depth, pixels, step, state, steps,
                            {texData, texShiftU, texMaskU, texMaskV}, {flatRw, flatGw, flatBw});
                        zb = depth;
                        fb = pixels;
                    }
                    else
]=] "${suffix}")
        string(REPLACE "#pragma once" "#pragma once\n#include \"BlitTexturedSpan.hpp\"" content "${content}")
        # Reject triangles with no covered pixel rows before reciprocal/UV setup.
        # Keep the existing degeneracy check and the original coverage arithmetic.
        string(FIND "${content}" "            const int startTop = fastCeilNonNeg(y0 - 0.5f);" begin)
        string(FIND "${content}" "            uint16_t *__restrict__ zbBase" end)
        math(EXPR length "${end} - ${begin}")
        string(SUBSTRING "${content}" ${begin} ${length} coverage)
        string(REPLACE "${coverage}" "" content "${content}")
        string(REPLACE "            const float invDet = FastMath::fastReciprocal(det);"
            "${coverage}            const float invDet = FastMath::fastReciprocal(det);" content "${content}")
    elseif(relative STREQUAL "Planar.hpp")
        string(FIND "${content}" "                    int16_t x = xStart;" begin)
        string(FIND "${content}" "                }\n\n                leftX_fixed" end)
        string(SUBSTRING "${content}" 0 ${begin} prefix)
        string(SUBSTRING "${content}" ${end} -1 suffix)
        string(CONCAT content "${prefix}" [=[                    sdk::shadow_span_detail::shade_span(row + xStart, fb + xStart, count,
                        xStart, depth_fixed, dz_dx, bl);
]=] "${suffix}")
        string(REPLACE "#pragma once" "#pragma once\n#include \"BlitShadowSpan.hpp\"" content "${content}")
        string(REPLACE [=[        struct alignas(4) PlanarBlend
        {
            uint32_t inv_a;
            uint32_t s_rb_a;
            uint32_t s_g_a;
        };]=] "        using PlanarBlend = sdk::shadow_span_detail::Blend;" content "${content}")
        string(FIND "${content}" "        PIP3D_ALWAYS_INLINE static inline uint16_t blendScalar(" begin)
        string(FIND "${content}" "        PIP3D_HOT inline void fillPlanarHalf(" end)
        string(SUBSTRING "${content}" 0 ${begin} prefix)
        string(SUBSTRING "${content}" ${end} -1 suffix)
        set(content "${prefix}${suffix}")
        string(REPLACE "            const float dz_dx2 = dz_dx * 2;\n" "" content "${content}")
    endif()
    string(SHA256 actual_hash "${content}")
    if(NOT actual_hash STREQUAL output_hash)
        message(FATAL_ERROR "Blit3D span integration output changed for ${relative}; normalized SHA256=${actual_hash}")
    endif()
    file(WRITE "${source}" "${content}")
endfunction()

configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/textured_span.hpp"
    "${blit3d_patched_include}/BlitTexturedSpan.hpp" COPYONLY)
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/shadow_span.hpp"
    "${blit3d_patched_include}/BlitShadowSpan.hpp" COPYONLY)
blit3d_adapt_raster_spans("Textured.hpp"
    cb3e7fc268c5f923e506a9e779b0235621f1a9b9e4e40499ff204a4942684701
    15a1add482cb0ce1fd4159c107f6dc970529ca3a61dd36c8d18cf3b57d4b8970)
blit3d_adapt_raster_spans("Planar.hpp"
    8f2b71914897bb7da4c8040f239c8319223e8f1e46c731e779f1ef9c94729d72
    883afe8e3401ea561e5b6d47fd0b4fa1e4b5ca32975465699ba00cd8fd059366)
