# Pip3D 498ceee4 patch: upstream has no raster work counters for profiling.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Read-only work counters, composed after the production span integration.
# Off builds preprocess every marker away; counter-on timings are diagnostic only.
function(blit3d_adapt_raster_profile relative expected_hash output_hash)
    set(source "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/${relative}")
    file(READ "${source}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 actual_hash "${content}")
    if(NOT actual_hash STREQUAL expected_hash)
        message(FATAL_ERROR "Blit3D raster counters require pinned ${relative}; normalized SHA256=${actual_hash}")
    endif()
    if(relative STREQUAL "Textured.hpp")
        string(REPLACE [=[#pragma once]=]
            [=[#pragma once
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
#include "BlitRasterProfile.hpp"
#endif]=] content "${content}")
        string(REPLACE [=[            const int startTop = fastCeilNonNeg(y0 - 0.5f);]=]
            [=[#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
            if(auto *p=sdk::raster_profile_detail::current) ++p->triangles;
#endif
            const int startTop = fastCeilNonNeg(y0 - 0.5f);]=] content "${content}")
        string(REPLACE [=[            if (!runTop && !runBottom)
                return true;]=]
            [=[            if (!runTop && !runBottom)
            {
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
                if(auto *p=sdk::raster_profile_detail::current) ++p->no_y_rows;
#endif
                return true;
            }]=] content "${content}")
        string(REPLACE [=[                if (count <= 0)
                    return;]=]
            [=[                if (count <= 0)
                    return;
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
                if(auto *p=sdk::raster_profile_detail::current)
                    p->textured_row(unsigned(count),Simple && !PixelArt,Flat,Affine,PixelArt);
#endif]=] content "${content}")
        string(REPLACE [=[                        sdk::textured_span_detail::State state{z_val, u_fixed, v_fixed, lr_cur, lg_cur, lb_cur};]=]
            [=[#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
                        if(auto *p=sdk::raster_profile_detail::current)
                            p->textured_chunk(zb,unsigned(step),z_val,z_step,sdk::textured_span_detail::selected_neon);
#endif
                        sdk::textured_span_detail::State state{z_val, u_fixed, v_fixed, lr_cur, lg_cur, lb_cur};]=] content "${content}")
    elseif(relative STREQUAL "Planar.hpp")
        string(REPLACE [=[#pragma once]=]
            [=[#pragma once
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
#include "BlitRasterProfile.hpp"
#endif]=] content "${content}")
        string(REPLACE [=[                    sdk::shadow_span_detail::shade_span(row + xStart, fb + xStart, count,
                        xStart, depth_fixed, dz_dx, bl);]=]
            [=[#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
                    if(auto *p=sdk::raster_profile_detail::current)
                        p->shadow_span(row+xStart,unsigned(count),unsigned(xStart),depth_fixed,dz_dx,
                            sdk::shadow_span_detail::depth_matches);
#endif
                    sdk::shadow_span_detail::shade_span(row + xStart, fb + xStart, count,
                        xStart, depth_fixed, dz_dx, bl);]=] content "${content}")
    endif()
    string(SHA256 actual_hash "${content}")
    if(NOT actual_hash STREQUAL output_hash)
        message(FATAL_ERROR "Blit3D raster-counter output changed for ${relative}; normalized SHA256=${actual_hash}")
    endif()
    file(WRITE "${source}" "${content}")
endfunction()
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/raster_profile.hpp"
    "${blit3d_patched_include}/BlitRasterProfile.hpp" COPYONLY)
blit3d_adapt_raster_profile("Textured.hpp"
    15a1add482cb0ce1fd4159c107f6dc970529ca3a61dd36c8d18cf3b57d4b8970
    66f94cc996f4641c3a5f52f06a3001eab748aac437c6f421b223d27e5a5bc585)
blit3d_adapt_raster_profile("Planar.hpp"
    883afe8e3401ea561e5b6d47fd0b4fa1e4b5ca32975465699ba00cd8fd059366
    764835732df732e9391f79bafae676f26ccea1de564e686a604ffd6b3432b65e)
