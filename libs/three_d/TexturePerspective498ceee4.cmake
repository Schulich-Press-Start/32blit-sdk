# Pip3D 498ceee4 patch: upstream perspective UVs are linear chords, not exact pixel-centre values.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Exact pixel-centre perspective UVs; depth/light/mip chunks remain unchanged.
# Applied last to staged copies only. A vendor upgrade must review both hashes.
function(blit3d_require_perspective_hash content expected label)
    string(SHA256 actual "${content}")
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "Blit3D perspective ${label} changed: SHA256=${actual}")
    endif()
endfunction()
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/perspective_span.hpp"
    "${blit3d_patched_include}/BlitPerspectiveSpan.hpp" COPYONLY)

# Textured.hpp: exact pinned input, reviewable replacements, exact output identity.
set(source "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Textured.hpp")
file(READ "${source}" content)
string(REPLACE "\r\n" "\n" content "${content}")
blit3d_require_perspective_hash("${content}" 66f94cc996f4641c3a5f52f06a3001eab748aac437c6f421b223d27e5a5bc585 "Textured.hpp input")
string(REPLACE [==[#pragma once
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
#include "BlitRasterProfile.hpp"
#endif
#include "BlitTexturedSpan.hpp"
#include "BlitRasterMath.hpp"
#include "BlitPixelArtSampling.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
]==]
[==[#pragma once
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
#include "BlitRasterProfile.hpp"
#endif
#include "BlitTexturedSpan.hpp"
#include "BlitRasterMath.hpp"
#include "BlitPerspectiveSpan.hpp"
#include "BlitPixelArtSampling.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
]==] content "${content}")
string(REPLACE [==[            const float dz_dx = (dz02 * dy12 - dy02 * dz12) * invDet;
            const float dz_dy = (dx02 * dz12 - dz02 * dx12) * invDet;

            const float texW = tex.widthFlt();
            const float texH = tex.heightFlt();

            const float tu0 = u0 * texW;
            const float tu1 = u1 * texW;
            const float tu2 = u2 * texW;
            const float tv0 = v0 * texH;
            const float tv1 = v1 * texH;
            const float tv2 = v2 * texH;

            const float q0 = Affine ? 1.0f : FastMath::fastReciprocal(w0);
            const float q1 = Affine ? 1.0f : FastMath::fastReciprocal(w1);
            const float q2 = Affine ? 1.0f : FastMath::fastReciprocal(w2);
            const float u_over_z0 = tu0 * q0;
            const float u_over_z1 = tu1 * q1;
]==]
[==[            const float dz_dx = (dz02 * dy12 - dy02 * dz12) * invDet;
            const float dz_dy = (dx02 * dz12 - dz02 * dx12) * invDet;

            const float texW = tex.widthFlt();
            const float texH = tex.heightFlt();

            const bool constantU = u0 == u1 && u1 == u2;
            const bool constantV = v0 == v1 && v1 == v2;

            // Subtract one common whole-texture origin, not one origin per
            // vertex: repeats/winding stay intact while coherent large UVs
            // retain their available fractional precision during interpolation.
            const float originU = PixelArt ? 0.0f : truncf(u0);
            const float originV = PixelArt ? 0.0f : truncf(v0);
            const float tu0 = (u0 - originU) * texW;
            const float tu1 = (u1 - originU) * texW;
            const float tu2 = (u2 - originU) * texW;
            const float tv0 = (v0 - originV) * texH;
            const float tv1 = (v1 - originV) * texH;
            const float tv2 = (v2 - originV) * texH;

            const float q0 = Affine ? 1.0f : FastMath::fastReciprocal(w0);
            const float q1 = Affine ? 1.0f : FastMath::fastReciprocal(w1);
            const float q2 = Affine ? 1.0f : FastMath::fastReciprocal(w2);
            const float u_over_z0 = tu0 * q0;
            const float u_over_z1 = tu1 * q1;
]==] content "${content}")
string(REPLACE [==[            const uint32_t flatRw = flatLight ? lmScale5(static_cast<uint32_t>(clamp(lr0, 0.0f, 1.0f) * 31.0f + 0.5f)) : 0;
            uint32_t flatGw = flatLight ? lmScale6(static_cast<uint32_t>(clamp(lg0, 0.0f, 1.0f) * 63.0f + 0.5f)) : 0;
            const uint32_t flatBw = flatLight ? lmScale5(static_cast<uint32_t>(clamp(lb0, 0.0f, 1.0f) * 31.0f + 0.5f)) : 0;

            float dlr_dx = 0.0f, dlg_dx = 0.0f, dlb_dx = 0.0f;
            float dlr_dy = 0.0f, dlg_dy = 0.0f, dlb_dy = 0.0f;
            int32_t lr_cur = 0, lg_cur = 0, lb_cur = 0;
            int32_t lr_step = 0, lg_step = 0, lb_step = 0;
            if (!flatLight)
            {
                const float dl_r02 = lr0 - lr2;
                const float dl_r12 = lr1 - lr2;
                const float dl_g02 = lg0 - lg2;
]==]
[==[            const uint32_t flatRw = flatLight ? lmScale5(static_cast<uint32_t>(clamp(lr0, 0.0f, 1.0f) * 31.0f + 0.5f)) : 0;
            uint32_t flatGw = flatLight ? lmScale6(static_cast<uint32_t>(clamp(lg0, 0.0f, 1.0f) * 63.0f + 0.5f)) : 0;
            const uint32_t flatBw = flatLight ? lmScale5(static_cast<uint32_t>(clamp(lb0, 0.0f, 1.0f) * 31.0f + 0.5f)) : 0;

            float dlr_dx = 0.0f, dlg_dx = 0.0f, dlb_dx = 0.0f;
            float dlr_dy = 0.0f, dlg_dy = 0.0f, dlb_dy = 0.0f;
            int32_t lr_step = 0, lg_step = 0, lb_step = 0;
            if (!flatLight)
            {
                const float dl_r02 = lr0 - lr2;
                const float dl_r12 = lr1 - lr2;
                const float dl_g02 = lg0 - lg2;
]==] content "${content}")
string(REPLACE [==[
                lr_step = static_cast<int32_t>(dlr_dx * (31.0f * 65536.0f));
                lg_step = static_cast<int32_t>(dlg_dx * (63.0f * 65536.0f));
                lb_step = static_cast<int32_t>(dlb_dx * (31.0f * 65536.0f));
            }

            auto drawSpanSubdivided = [&]<bool Simple, bool Flat>(int y, int16_t x_start, int16_t x_end)
            {
                int16_t count = x_end - x_start + 1;
                if (count <= 0)
                    return;
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
                if(auto *p=sdk::raster_profile_detail::current)
                    p->textured_row(unsigned(count),Simple && !PixelArt,Flat,Affine,PixelArt);
#endif

                const float dy_factor = (static_cast<float>(y) + 0.5f - y2);
                const float pixelArtRowQ = PixelArt ? q2 + dy_factor * dq_dy : 0.0f;
                const float pixelArtRowU = PixelArt ? u_over_z2 + dy_factor * du_over_z_dy : 0.0f;
                const float pixelArtRowV = PixelArt ? v_over_z2 + dy_factor * dv_over_z_dy : 0.0f;
                const float z_dy_term = z2 + dy_factor * dz_dy;

                float q = q2 + dy_factor * dq_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dq_dx;
                float u_over_z = u_over_z2 + dy_factor * du_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * du_over_z_dx;
                float v_over_z = v_over_z2 + dy_factor * dv_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dv_over_z_dx;

                float w_start = Affine ? 1.0f : FastMath::fastReciprocal(q);
                float u = u_over_z * w_start;
                float v = v_over_z * w_start;

                int16_t cur_x = x_start;

                size_t index = static_cast<size_t>(y) * width + cur_x;
                uint16_t *__restrict__ zb = zbBase + index;
                uint16_t *__restrict__ fb = frameBuffer + index;
]==]
[==[
                lr_step = static_cast<int32_t>(dlr_dx * (31.0f * 65536.0f));
                lg_step = static_cast<int32_t>(dlg_dx * (63.0f * 65536.0f));
                lb_step = static_cast<int32_t>(dlb_dx * (31.0f * 65536.0f));
            }

            auto drawSpanSubdivided = [=]<bool Simple, bool Flat>(int y, int16_t x_start, int16_t x_end)
            {
                int16_t count = x_end - x_start + 1;
                if (count <= 0)
                    return;
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
                if(auto *p=sdk::raster_profile_detail::current)
                    p->textured_row(unsigned(count),Simple && !PixelArt,Flat,Affine,PixelArt);
#endif

                int32_t lr_cur = 0, lg_cur = 0, lb_cur = 0;
                const float dy_factor = (static_cast<float>(y) + 0.5f - y2);
                const float pixelArtRowQ = PixelArt ? q2 + dy_factor * dq_dy : 0.0f;
                const float pixelArtRowU = PixelArt ? u_over_z2 + dy_factor * du_over_z_dy : 0.0f;
                const float pixelArtRowV = PixelArt ? v_over_z2 + dy_factor * dv_over_z_dy : 0.0f;
                const float z_dy_term = z2 + dy_factor * dz_dy;
                // Constant q makes perspective UV linear; retain the existing
                // fixed-point linear span without introducing chord distortion.
                // Pixel Art shares this loop through a colour-producing span policy.
                if (Simple && !Affine && dq_dx != 0.0f)
                {
                    const float row_q = q2 + dy_factor * dq_dy;
                    const float row_uq = u_over_z2 + dy_factor * du_over_z_dy;
                    const float row_vq = v_over_z2 + dy_factor * dv_over_z_dy;
                    int16_t cur_x = x_start;
                    const size_t index = static_cast<size_t>(y) * width + cur_x;
                    uint16_t *depth = zbBase + index;
                    uint16_t *pixels = frameBuffer + index;
                    while (count > 0)
                    {
                        const int16_t step = count > 16 ? 16 : count;
                        const float px = static_cast<float>(cur_x) + 0.5f - x2;
                        const float z_scaled_start = z_dy_term + px * dz_dx;
                        const int32_t z_val = static_cast<int32_t>(z_scaled_start * 16384.0f);
                        int32_t r = 0, g = 0, b = 0;
                        if constexpr (!Flat)
                        {
                            r = static_cast<int32_t>((lr2 + dlr_dx * px + dlr_dy * dy_factor) * (31.0f * 65536.0f));
                            g = static_cast<int32_t>((lg2 + dlg_dx * px + dlg_dy * dy_factor) * (63.0f * 65536.0f));
                            b = static_cast<int32_t>((lb2 + dlb_dx * px + dlb_dy * dy_factor) * (31.0f * 65536.0f));
                        }
                        sdk::textured_span_detail::State state{z_val,0,0,r,g,b};
                        const sdk::textured_span_detail::Steps steps{z_step,0,0,lr_step,lg_step,lb_step};
                        if constexpr (PixelArt)
                        {
                            sdk::pixel_art_detail::PerspectiveSpan mapping{
                                row_q,row_uq,row_vq,dq_dx,du_over_z_dx,dv_over_z_dx,dq_dy,du_over_z_dy,dv_over_z_dy,
                                x2,cur_x,texData,texMaskU,texMaskV,constantU,constantV,tu0,tv0};
                            sdk::mapped_span_detail::draw_scalar_with_addresses<Flat>(depth,pixels,step,state,steps,
                                {texData,texShiftU,texMaskU,texMaskV},{flatRw,flatGw,flatBw},mapping);
                        }
                        else
                        {
                            sdk::mapped_span_detail::ExactPerspective mapping{
                                row_q,row_uq,row_vq,dq_dx,du_over_z_dx,dv_over_z_dx,x2,cur_x,
                                texShiftU,texMaskU,texMaskV,constantU,constantV,tu0,tv0};
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
                            if(auto *p=sdk::raster_profile_detail::current)
                                p->textured_chunk(depth,unsigned(step),z_val,z_step,!Flat && sdk::textured_span_detail::selected_neon);
#endif
                            if constexpr (Flat)
                                sdk::mapped_span_detail::draw_scalar_with_addresses<Flat>(depth,pixels,step,state,steps,
                                    {texData,texShiftU,texMaskU,texMaskV},{flatRw,flatGw,flatBw},mapping);
                            else
                                sdk::mapped_span_detail::draw_with_addresses<Flat>(depth,pixels,step,state,steps,
                                    {texData,texShiftU,texMaskU,texMaskV},{flatRw,flatGw,flatBw},mapping);
                        }
                        cur_x += step;
                        count -= step;
                    }
                    return;
                }

                float q = q2 + dy_factor * dq_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dq_dx;
                float u_over_z = u_over_z2 + dy_factor * du_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * du_over_z_dx;
                float v_over_z = v_over_z2 + dy_factor * dv_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dv_over_z_dx;

                float w_start = Affine ? 1.0f : FastMath::fastReciprocal(q);
                float u = constantU ? tu0 : u_over_z * w_start;
                float v = constantV ? tv0 : v_over_z * w_start;

                int16_t cur_x = x_start;

                size_t index = static_cast<size_t>(y) * width + cur_x;
                uint16_t *__restrict__ zb = zbBase + index;
                uint16_t *__restrict__ fb = frameBuffer + index;
]==] content "${content}")
string(REPLACE [==[
                    const float next_q = q + step * dq_dx;
                    const float next_u_over_z = u_over_z + step * du_over_z_dx;
                    const float next_v_over_z = v_over_z + step * dv_over_z_dx;

                    const float next_w = Affine ? 1.0f : FastMath::fastReciprocal(next_q);
                    const float next_u = next_u_over_z * next_w;
                    const float next_v = next_v_over_z * next_w;

                    const float inv_step = Affine ? 0.0f : (likely(step == 16) ? 0.0625f : FastMath::fastReciprocal(static_cast<float>(step)));
                    const float du = Affine ? du_over_z_dx : (next_u - u) * inv_step;
                    const float dv = Affine ? dv_over_z_dx : (next_v - v) * inv_step;

                    int32_t u_fixed = (PixelArt ? 0 : static_cast<int32_t>(u * 65536.0f));
                    int32_t v_fixed = (PixelArt ? 0 : static_cast<int32_t>(v * 65536.0f));
                    const int32_t du_fixed = (PixelArt ? 0 : static_cast<int32_t>(du * 65536.0f));
                    const int32_t dv_fixed = (PixelArt ? 0 : static_cast<int32_t>(dv * 65536.0f));

                    bool chunkDither = false;
                    uint32_t chunkFracLod = 0;
                    const uint16_t *chunkTexData = texData;
                    uint32_t chunkTexShift = texShiftU;
                    uint32_t chunkTexMaskU = texMaskU;
]==]
[==[
                    const float next_q = q + step * dq_dx;
                    const float next_u_over_z = u_over_z + step * du_over_z_dx;
                    const float next_v_over_z = v_over_z + step * dv_over_z_dx;

                    const float next_w = Affine ? 1.0f : FastMath::fastReciprocal(next_q);
                    const float next_u = constantU ? tu0 : next_u_over_z * next_w;
                    const float next_v = constantV ? tv0 : next_v_over_z * next_w;

                    const float inv_step = Affine ? 0.0f : (likely(step == 16) ? 0.0625f : FastMath::fastReciprocal(static_cast<float>(step)));
                    const float du = Affine ? du_over_z_dx : (next_u - u) * inv_step;
                    const float dv = Affine ? dv_over_z_dx : (next_v - v) * inv_step;

                    int32_t u_fixed = ((PixelArt || (!Affine && dq_dx != 0.0f)) ? 0 : sdk::perspective_span_detail::fixed_coordinate(u, texW));
                    int32_t v_fixed = ((PixelArt || (!Affine && dq_dx != 0.0f)) ? 0 : sdk::perspective_span_detail::fixed_coordinate(v, texH));
                    const int32_t du_fixed = ((PixelArt || (!Affine && dq_dx != 0.0f)) ? 0 : sdk::perspective_span_detail::fixed_step(du, texW));
                    const int32_t dv_fixed = ((PixelArt || (!Affine && dq_dx != 0.0f)) ? 0 : sdk::perspective_span_detail::fixed_step(dv, texH));

                    bool chunkDither = false;
                    uint32_t chunkFracLod = 0;
                    const uint16_t *chunkTexData = texData;
                    uint32_t chunkTexShift = texShiftU;
                    uint32_t chunkTexMaskU = texMaskU;
]==] content "${content}")
string(REPLACE [==[                        {
                            // Evaluate UV/w at this pixel, not a 16-pixel chunk's linear
                            // approximation: subpixel edge bands must not jump at chunk resets.
                            const float px = static_cast<float>(px_x) + 0.5f - x2;
                            const float sampleQ = pixelArtRowQ + px * dq_dx;
                            const float invQ = Affine ? 1.0f : 1.0f / sampleQ;
                            const float sampleU = (pixelArtRowU + px * du_over_z_dx) * invQ;
                            const float sampleV = (pixelArtRowV + px * dv_over_z_dx) * invQ;
                            const float mipScale = 1.0f / static_cast<float>(1u << ush);
                            const float footprintU = std::clamp(
                                (fabsf((du_over_z_dx - sampleU * dq_dx) * invQ) +
                                 fabsf((du_over_z_dy - sampleU * dq_dy) * invQ)) * mipScale, 1e-6f, 1.0f);
                            const float footprintV = std::clamp(
                                (fabsf((dv_over_z_dx - sampleV * dq_dx) * invQ) +
                                 fabsf((dv_over_z_dy - sampleV * dq_dy) * invQ)) * mipScale, 1e-6f, 1.0f);
                            return sdk::pixel_art_detail::sample_wrapped(
                                td, tmu, tmv, sampleU * mipScale, sampleV * mipScale, footprintU, footprintV).color;
                        }
                        else
                        {
                            const uint32_t tu = (static_cast<uint32_t>(u_fixed >> (16 + ush))) & tmu;
                            const uint32_t tv = (static_cast<uint32_t>(v_fixed >> (16 + ush))) & tmv;
                            return td[(tv << tsh) | tu];
                        }
                    };

                    if constexpr (Simple && !PixelArt)
                    {
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
]==]
[==[                        {
                            // Evaluate UV/w at this pixel, not a 16-pixel chunk's linear
                            // approximation: subpixel edge bands must not jump at chunk resets.
                            const float px = static_cast<float>(px_x) + 0.5f - x2;
                            const float sampleQ = pixelArtRowQ + px * dq_dx;
                            const float invQ = Affine ? 1.0f : 1.0f / sampleQ;
                            const float sampleU = constantU ? tu0 : (pixelArtRowU + px * du_over_z_dx) * invQ;
                            const float sampleV = constantV ? tv0 : (pixelArtRowV + px * dv_over_z_dx) * invQ;
                            const float mipScale = 1.0f / static_cast<float>(1u << ush);
                            const float footprintU = std::clamp(
                                (fabsf((du_over_z_dx - sampleU * dq_dx) * invQ) +
                                 fabsf((du_over_z_dy - sampleU * dq_dy) * invQ)) * mipScale, 1e-6f, 1.0f);
                            const float footprintV = std::clamp(
                                (fabsf((dv_over_z_dx - sampleV * dq_dx) * invQ) +
                                 fabsf((dv_over_z_dy - sampleV * dq_dy) * invQ)) * mipScale, 1e-6f, 1.0f);
                            return sdk::pixel_art_detail::sample_wrapped(
                                td, tmu, tmv, sampleU * mipScale, sampleV * mipScale, footprintU, footprintV).color;
                        }
                        else
                        {
                            if constexpr (!Affine)
                            {
                                const float px = static_cast<float>(px_x) + 0.5f - x2;
                                const float sampleQ = q2 + dy_factor * dq_dy + px * dq_dx;
                                const float invQ = 1.0f / sampleQ;
                                const float sampleU = constantU ? tu0 : (u_over_z2 + dy_factor * du_over_z_dy + px * du_over_z_dx) * invQ;
                                const float sampleV = constantV ? tv0 : (v_over_z2 + dy_factor * dv_over_z_dy + px * dv_over_z_dx) * invQ;
                                const float mipScale = 1.0f / static_cast<float>(1u << ush);
                                const uint32_t tu = sdk::perspective_span_detail::nearest_texel(sampleU * mipScale, tmu);
                                const uint32_t tv = sdk::perspective_span_detail::nearest_texel(sampleV * mipScale, tmv);
                                return td[(tv << tsh) | tu];
                            }
                            else
                            {
                                const uint32_t tu = (static_cast<uint32_t>(u_fixed >> (16 + ush))) & tmu;
                                const uint32_t tv = (static_cast<uint32_t>(v_fixed >> (16 + ush))) & tmv;
                                return td[(tv << tsh) | tu];
                            }
                        }
                    };

                    if constexpr (Simple && !PixelArt)
                    {
#if defined(BLIT3D_RASTER_PROFILE) && BLIT3D_RASTER_PROFILE
]==] content "${content}")
string(REPLACE [==[                        if constexpr (!Flat)
                        {
                            r = static_cast<int32_t>((lr2 + dlr_dx * px + dlr_dy * dy_factor) * (31.0f * 65536.0f));
                            g = static_cast<int32_t>((lg2 + dlg_dx * px + dlg_dy * dy_factor) * (63.0f * 65536.0f));
                            b = static_cast<int32_t>((lb2 + dlb_dx * px + dlb_dy * dy_factor) * (31.0f * 65536.0f));
                        }
                        sdk::textured_span_detail::State state{z_val,0,0,r,g,b};
]==]
[==[                        if constexpr (!Flat)
                        {
                            sdk::perspective_span_detail::gradient_origin(r, g, b,
                                lr2, lg2, lb2, dlr_dx, dlg_dx, dlb_dx, dlr_dy, dlg_dy, dlb_dy, px, dy_factor);
                        }
                        sdk::textured_span_detail::State state{z_val,0,0,r,g,b};
]==] content "${content}")
string(REPLACE [==[                    {
                        const float px = (static_cast<float>(cur_x) + 0.5f) - x2;
                        lr_cur = static_cast<int32_t>((lr2 + dlr_dx * px + dlr_dy * dy_factor) * (31.0f * 65536.0f));
                        lg_cur = static_cast<int32_t>((lg2 + dlg_dx * px + dlg_dy * dy_factor) * (63.0f * 65536.0f));
                        lb_cur = static_cast<int32_t>((lb2 + dlb_dx * px + dlb_dy * dy_factor) * (31.0f * 65536.0f));
                    }

]==]
[==[                    {
                        const float px = (static_cast<float>(cur_x) + 0.5f) - x2;
                        sdk::perspective_span_detail::gradient_origin(lr_cur, lg_cur, lb_cur,
                            lr2, lg2, lb2, dlr_dx, dlg_dx, dlb_dx, dlr_dy, dlg_dy, dlb_dy, px, dy_factor);
                    }

]==] content "${content}")
blit3d_require_perspective_hash("${content}" 1a009026a7eed0e354c4645fbc8ce8c4725564428d506d592e2205f6395ba0e0 "Textured.hpp output")
file(WRITE "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Textured.hpp" "${content}")

# Lightmap.hpp: exact pinned input, reviewable replacements, exact output identity.
set(source "${blit3d_pip_root}/Rendering/Pipeline/Rasterizer/Lightmap.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
file(READ "${source}" content)
string(REPLACE "\r\n" "\n" content "${content}")
blit3d_require_perspective_hash("${content}" e05766a075487ba5b201ec71747f31fb5f8b0dcaaa7bc3993b3922e8f8c692a9 "Lightmap.hpp input")
string(REPLACE [==[            uint8_t maxMipLevel = 0;
            bool hasMipmaps = false;
            const uint32_t *mipOffsets = nullptr;
            const uint8_t *mipShiftUArr = nullptr;
            const uint8_t *mipShiftVArr = nullptr;

            if constexpr (kTextured)
            {
                const Texture &t = *tex;
                const float texW = t.widthFlt();
                const float texH = t.heightFlt();
                u0 *= texW;
                u1 *= texW;
                u2 *= texW;
                v0 *= texH;
                v1 *= texH;
                v2 *= texH;

                texData = t.data;
                texShiftU = t.shiftU;
                texMaskU = t.maskU();
                texMaskV = t.maskV();
                mipData = t.mipData;
]==]
[==[            uint8_t maxMipLevel = 0;
            bool hasMipmaps = false;
            const uint32_t *mipOffsets = nullptr;
            const uint8_t *mipShiftUArr = nullptr;
            const uint8_t *mipShiftVArr = nullptr;

            const bool constantU = u0 == u1 && u1 == u2;
            const bool constantV = v0 == v1 && v1 == v2;
            const bool constantMu = mu0 == mu1 && mu1 == mu2;
            const bool constantMv = mv0 == mv1 && mv1 == mv2;

            if constexpr (kTextured)
            {
                const Texture &t = *tex;
                const float texW = t.widthFlt();
                const float texH = t.heightFlt();
                const float originU = truncf(u0);
                const float originV = truncf(v0);
                u0 = (u0 - originU) * texW;
                u1 = (u1 - originU) * texW;
                u2 = (u2 - originU) * texW;
                v0 = (v0 - originV) * texH;
                v1 = (v1 - originV) * texH;
                v2 = (v2 - originV) * texH;

                texData = t.data;
                texShiftU = t.shiftU;
                texMaskU = t.maskU();
                texMaskV = t.maskV();
                mipData = t.mipData;
]==] content "${content}")
string(REPLACE [==[                int16_t count = x_end - x_start + 1;
                if (count <= 0)
                    return;
                const float dy_factor = (static_cast<float>(y) + 0.5f - y2);
                const float z_dy_term = z2 + dy_factor * dz_dy;
                float q = q2 + dy_factor * dq_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dq_dx;
                float mu_over_z = mu_over_z2 + dy_factor * dmu_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dmu_over_z_dx;
                float mv_over_z = mv_over_z2 + dy_factor * dmv_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dmv_over_z_dx;
                float u_over_z = 0.0f, v_over_z = 0.0f;
                if constexpr (kTextured)
                {
                    u_over_z = u_over_z2 + dy_factor * du_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * du_over_z_dx;
                    v_over_z = v_over_z2 + dy_factor * dv_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dv_over_z_dx;
                }

                float w_start = FastMath::fastReciprocal(q);
                float mu = mu_over_z * w_start;
                float mv = mv_over_z * w_start;
                float u = 0.0f, v = 0.0f;
                if constexpr (kTextured)
                {
                    u = u_over_z * w_start;
                    v = v_over_z * w_start;
                }
]==]
[==[                int16_t count = x_end - x_start + 1;
                if (count <= 0)
                    return;
                const float dy_factor = (static_cast<float>(y) + 0.5f - y2);
                const float z_dy_term = z2 + dy_factor * dz_dy;
                float q = q2 + dy_factor * dq_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dq_dx;
                float u_over_z = 0.0f, v_over_z = 0.0f;
                if constexpr (kTextured)
                {
                    u_over_z = u_over_z2 + dy_factor * du_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * du_over_z_dx;
                    v_over_z = v_over_z2 + dy_factor * dv_over_z_dy + ((static_cast<float>(x_start) + 0.5f) - x2) * dv_over_z_dx;
                }

                float w_start = FastMath::fastReciprocal(q);
                float u = 0.0f, v = 0.0f;
                if constexpr (kTextured)
                {
                    u = u_over_z * w_start;
                    v = v_over_z * w_start;
                }
]==] content "${content}")
string(REPLACE [==[                uint32_t cacheLR = 0, cacheLG = 0, cacheLB = 0;

                while (count > 0)
                {
                    const int16_t step = (count > 16) ? 16 : count;
                    const float next_q = q + step * dq_dx;
                    const float next_mu_over_z = mu_over_z + step * dmu_over_z_dx;
                    const float next_mv_over_z = mv_over_z + step * dmv_over_z_dx;
                    float next_u_over_z = 0.0f, next_v_over_z = 0.0f;
                    if constexpr (kTextured)
                    {
                        next_u_over_z = u_over_z + step * du_over_z_dx;
                        next_v_over_z = v_over_z + step * dv_over_z_dx;
                    }
                    const float next_w = FastMath::fastReciprocal(next_q);
                    const float next_mu = next_mu_over_z * next_w;
                    const float next_mv = next_mv_over_z * next_w;
                    float next_u = 0.0f, next_v = 0.0f;
                    if constexpr (kTextured)
                    {
                        next_u = next_u_over_z * next_w;
                        next_v = next_v_over_z * next_w;
                    }
                    const float inv_step = likely(step == 16) ? 0.0625f : FastMath::fastReciprocal(static_cast<float>(step));

                    int32_t u_fixed = 0, v_fixed = 0, du_fixed = 0, dv_fixed = 0;
                    if constexpr (kTextured)
                    {
                        u_fixed = static_cast<int32_t>(u * 65536.0f);
                        v_fixed = static_cast<int32_t>(v * 65536.0f);
                        const float du = (next_u - u) * inv_step;
                        const float dv = (next_v - v) * inv_step;
                        du_fixed = static_cast<int32_t>(du * 65536.0f);
                        dv_fixed = static_cast<int32_t>(dv * 65536.0f);
                    }

                    int32_t lmX_fixed = static_cast<int32_t>(mu * 65536.0f) * lmW;
                    int32_t lmY_fixed = static_cast<int32_t>(mv * 65536.0f) * lmH;
                    const int32_t lmStepX = static_cast<int32_t>((static_cast<int32_t>(next_mu * 65536.0f) * lmW - lmX_fixed) * inv_step);
                    const int32_t lmStepY = static_cast<int32_t>((static_cast<int32_t>(next_mv * 65536.0f) * lmH - lmY_fixed) * inv_step);

                    const float z_scaled_start = z_dy_term + (static_cast<float>(cur_x) + 0.5f - x2) * dz_dx;
                    int32_t z_val = static_cast<int32_t>(z_scaled_start * 16384.0f);

                    bool chunkDither = false;
                    uint32_t chunkFracLod = 0;
]==]
[==[                uint32_t cacheLR = 0, cacheLG = 0, cacheLB = 0;

                while (count > 0)
                {
                    const int16_t step = (count > 16) ? 16 : count;
                    const float next_q = q + step * dq_dx;
                    float next_u_over_z = 0.0f, next_v_over_z = 0.0f;
                    if constexpr (kTextured)
                    {
                        next_u_over_z = u_over_z + step * du_over_z_dx;
                        next_v_over_z = v_over_z + step * dv_over_z_dx;
                    }
                    const float next_w = FastMath::fastReciprocal(next_q);
                    float next_u = 0.0f, next_v = 0.0f;
                    if constexpr (kTextured)
                    {
                        next_u = next_u_over_z * next_w;
                        next_v = next_v_over_z * next_w;
                    }
                    // Reconstruct all sampled attributes at the pixel centre.
                    // Keep the original depth/mip chunk boundaries and the
                    // atlas's normalized-16.16 conversion order.
                    auto sampleInvQ = [&](int16_t px_x) -> float
                    {
                        const float px = static_cast<float>(px_x) + 0.5f - x2;
                        return 1.0f / (q2 + dy_factor * dq_dy + px * dq_dx);
                    };
                    auto sampleLightmap = [&](int16_t px_x, float invQ, int32_t &lx, int32_t &ly)
                    {
                        const float px = static_cast<float>(px_x) + 0.5f - x2;
                        const float sampleMu = constantMu ? mu0 : (mu_over_z2 + dy_factor * dmu_over_z_dy + px * dmu_over_z_dx) * invQ;
                        const float sampleMv = constantMv ? mv0 : (mv_over_z2 + dy_factor * dmv_over_z_dy + px * dmv_over_z_dx) * invQ;
                        lx = static_cast<int32_t>(sampleMu * 65536.0f) * lmW;
                        ly = static_cast<int32_t>(sampleMv * 65536.0f) * lmH;
                    };
                    int32_t lmX_fixed, lmY_fixed;
                    sampleLightmap(cur_x, sampleInvQ(cur_x), lmX_fixed, lmY_fixed);

                    const float z_scaled_start = z_dy_term + (static_cast<float>(cur_x) + 0.5f - x2) * dz_dx;
                    int32_t z_val = static_cast<int32_t>(z_scaled_start * 16384.0f);

                    bool chunkDither = false;
                    uint32_t chunkFracLod = 0;
]==] content "${content}")
string(REPLACE [==[                    PIP3D_PREFETCH_R(fb + 16);
                    if constexpr (kTextured)
                        PIP3D_PREFETCH_R(chunkTexData);

                    const int16_t baseY = static_cast<int16_t>(y);

                    auto fetchTexel = [&](int16_t px_x) -> uint16_t
                    {
                        uint16_t texColor = 0;
                        if constexpr (kTextured)
                        {
                            const uint16_t *td;
                            uint32_t tsh, tmu, tmv;
]==]
[==[                    PIP3D_PREFETCH_R(fb + 16);
                    if constexpr (kTextured)
                        PIP3D_PREFETCH_R(chunkTexData);

                    const int16_t baseY = static_cast<int16_t>(y);

                    auto fetchTexel = [&](int16_t px_x, float invQ) -> uint16_t
                    {
                        uint16_t texColor = 0;
                        if constexpr (kTextured)
                        {
                            const uint16_t *td;
                            uint32_t tsh, tmu, tmv;
]==] content "${content}")
string(REPLACE [==[                                    tsh = chunkTexShift;
                                    tmu = chunkTexMaskU;
                                    tmv = chunkTexMaskV;
                                    ush = chunkUVShift;
                                }
                            }
                            const uint32_t tu = (static_cast<uint32_t>(u_fixed >> (16 + ush))) & tmu;
                            const uint32_t tv = (static_cast<uint32_t>(v_fixed >> (16 + ush))) & tmv;
                            texColor = td[(tv << tsh) | tu];
                        }
                        return texColor;
                    };

                    bool uniformChunk = false;
                    uint32_t uniR = 0, uniG = 0, uniB = 0;
                    {
                        const int32_t lmX0 = lmX_fixed >> 16;
                        const int32_t lmY0 = lmY_fixed >> 16;
                        const int32_t lmXe = ((lmX_fixed + (step - 1) * lmStepX) >> 16);
                        const int32_t lmYe = ((lmY_fixed + (step - 1) * lmStepY) >> 16);
                        const int32_t lmXlo = (lmX0 < lmXe) ? lmX0 : lmXe;
                        const int32_t lmXhi = (lmX0 < lmXe) ? lmXe : lmX0;
                        const int32_t lmYlo = (lmY0 < lmYe) ? lmY0 : lmYe;
                        const int32_t lmYhi = (lmY0 < lmYe) ? lmYe : lmY0;
                        if (lmXlo >= 0 && lmYlo >= 0 &&
                            lmXhi + lmOvershoot < lmW && lmYhi + lmOvershoot < lmH)
]==]
[==[                                    tsh = chunkTexShift;
                                    tmu = chunkTexMaskU;
                                    tmv = chunkTexMaskV;
                                    ush = chunkUVShift;
                                }
                            }
                            const float px = static_cast<float>(px_x) + 0.5f - x2;
                            const float sampleU = constantU ? u0 : (u_over_z2 + dy_factor * du_over_z_dy + px * du_over_z_dx) * invQ;
                            const float sampleV = constantV ? v0 : (v_over_z2 + dy_factor * dv_over_z_dy + px * dv_over_z_dx) * invQ;
                            const float mipScale = 1.0f / static_cast<float>(1u << ush);
                            const uint32_t tu = sdk::perspective_span_detail::nearest_texel(sampleU * mipScale, tmu);
                            const uint32_t tv = sdk::perspective_span_detail::nearest_texel(sampleV * mipScale, tmv);
                            texColor = td[(tv << tsh) | tu];
                        }
                        return texColor;
                    };

                    bool uniformChunk = false;
                    uint32_t uniR = 0, uniG = 0, uniB = 0;
                    {
                        const int32_t lmX0 = lmX_fixed >> 16;
                        const int32_t lmY0 = lmY_fixed >> 16;
                        int32_t lmX_end, lmY_end;
                        const int16_t end_x = cur_x + step - 1;
                        sampleLightmap(end_x, sampleInvQ(end_x), lmX_end, lmY_end);
                        const int32_t lmXe = lmX_end >> 16;
                        const int32_t lmYe = lmY_end >> 16;
                        const int32_t lmXlo = (lmX0 < lmXe) ? lmX0 : lmXe;
                        const int32_t lmXhi = (lmX0 < lmXe) ? lmXe : lmX0;
                        const int32_t lmYlo = (lmY0 < lmYe) ? lmY0 : lmYe;
                        const int32_t lmYhi = (lmY0 < lmYe) ? lmYe : lmY0;
                        if (lmXlo >= 0 && lmYlo >= 0 &&
                            lmXhi + lmOvershoot < lmW && lmYhi + lmOvershoot < lmH)
]==] content "${content}")
string(REPLACE [==[                            if (d > curr)
                            {
                                *zb = d;
                                uint16_t litColor = fastLitColor;
                                if constexpr (kTextured)
                                {
                                    const uint16_t texColor = fetchTexel(cur_x + i);
                                    const uint32_t tr = (texColor >> 11) & 0x1F;
                                    const uint32_t tg = (texColor >> 5) & 0x3F;
                                    const uint32_t tb = texColor & 0x1F;

                                    litColor = static_cast<uint16_t>(
                                        (((tr * uniR + 16) >> 5) << 11) |
]==]
[==[                            if (d > curr)
                            {
                                *zb = d;
                                uint16_t litColor = fastLitColor;
                                if constexpr (kTextured)
                                {
                                    const uint16_t texColor = fetchTexel(cur_x + i, sampleInvQ(cur_x + i));
                                    const uint32_t tr = (texColor >> 11) & 0x1F;
                                    const uint32_t tg = (texColor >> 5) & 0x3F;
                                    const uint32_t tb = texColor & 0x1F;

                                    litColor = static_cast<uint16_t>(
                                        (((tr * uniR + 16) >> 5) << 11) |
]==] content "${content}")
string(REPLACE [==[                                if (fogEnabled)
                                    *fb = foggedColor(litColor, d, fogColorRb, fogColorG, fogColor);
                                else
                                    *fb = litColor;
                            }
                            z_val += z_step;
                            if constexpr (kTextured)
                            {
                                u_fixed += du_fixed;
                                v_fixed += dv_fixed;
                            }
                            ++zb;
                            ++fb;
                        }
                    }
                    else if (lmMode == LMSampling::Dithered)
                    {
]==]
[==[                                if (fogEnabled)
                                    *fb = foggedColor(litColor, d, fogColorRb, fogColorG, fogColor);
                                else
                                    *fb = litColor;
                            }
                            z_val += z_step;
                            ++zb;
                            ++fb;
                        }
                    }
                    else if (lmMode == LMSampling::Dithered)
                    {
]==] content "${content}")
string(REPLACE [==[                        {
                            const uint16_t d = static_cast<uint16_t>(z_val >> 14);
                            const uint16_t curr = *zb & Z_DEPTH_MASK;
                            if (d > curr)
                            {
                                *zb = d;
                                uint32_t tr, tg, tb;
                                if constexpr (kTextured)
                                {
                                    const uint16_t texColor = fetchTexel(cur_x + i);
                                    tr = (texColor >> 11) & 0x1F;
                                    tg = (texColor >> 5) & 0x3F;
                                    tb = texColor & 0x1F;
                                }
                                else
                                {
                                    tr = sr;
                                    tg = sg;
                                    tb = sb;
                                }

                                const int16_t px_x = cur_x + i;
                                const int32_t sx = (lmX_fixed >> 16) +
                                                   (((static_cast<uint32_t>(lmX_fixed >> 8) & 0xFFu) >
                                                     static_cast<uint32_t>(::pip3D::detail::kBayerMatrix10Bit[baseY & 3][px_x & 3] >> 2))
                                                        ? 1
                                                        : 0);
                                const int32_t sy = (lmY_fixed >> 16) +
]==]
[==[                        {
                            const uint16_t d = static_cast<uint16_t>(z_val >> 14);
                            const uint16_t curr = *zb & Z_DEPTH_MASK;
                            if (d > curr)
                            {
                                *zb = d;
                                const int16_t px_x = cur_x + i;
                                const float invQ = sampleInvQ(px_x);
                                uint32_t tr, tg, tb;
                                if constexpr (kTextured)
                                {
                                    const uint16_t texColor = fetchTexel(px_x, invQ);
                                    tr = (texColor >> 11) & 0x1F;
                                    tg = (texColor >> 5) & 0x3F;
                                    tb = texColor & 0x1F;
                                }
                                else
                                {
                                    tr = sr;
                                    tg = sg;
                                    tb = sb;
                                }

                                sampleLightmap(px_x, invQ, lmX_fixed, lmY_fixed);
                                const int32_t sx = (lmX_fixed >> 16) +
                                                   (((static_cast<uint32_t>(lmX_fixed >> 8) & 0xFFu) >
                                                     static_cast<uint32_t>(::pip3D::detail::kBayerMatrix10Bit[baseY & 3][px_x & 3] >> 2))
                                                        ? 1
                                                        : 0);
                                const int32_t sy = (lmY_fixed >> 16) +
]==] content "${content}")
string(REPLACE [==[                                if (fogEnabled)
                                    *fb = foggedColor(litColor, d, fogColorRb, fogColorG, fogColor);
                                else
                                    *fb = litColor;
                            }
                            z_val += z_step;
                            if constexpr (kTextured)
                            {
                                u_fixed += du_fixed;
                                v_fixed += dv_fixed;
                            }
                            lmX_fixed += lmStepX;
                            lmY_fixed += lmStepY;
                            ++zb;
                            ++fb;
                        }
                    }
                    else
                    {
]==]
[==[                                if (fogEnabled)
                                    *fb = foggedColor(litColor, d, fogColorRb, fogColorG, fogColor);
                                else
                                    *fb = litColor;
                            }
                            z_val += z_step;
                            ++zb;
                            ++fb;
                        }
                    }
                    else
                    {
]==] content "${content}")
string(REPLACE [==[                        {
                            const uint16_t d = static_cast<uint16_t>(z_val >> 14);
                            const uint16_t curr = *zb & Z_DEPTH_MASK;
                            if (d > curr)
                            {
                                *zb = d;
                                uint32_t tr, tg, tb;
                                if constexpr (kTextured)
                                {
                                    const uint16_t texColor = fetchTexel(cur_x + i);
                                    tr = (texColor >> 11) & 0x1F;
                                    tg = (texColor >> 5) & 0x3F;
                                    tb = texColor & 0x1F;
                                }
                                else
                                {
                                    tr = sr;
                                    tg = sg;
                                    tb = sb;
                                }
                                uint32_t lr, lg, lb;
                                const int32_t tx = lmX_fixed >> 16;
                                const int32_t ty = lmY_fixed >> 16;
                                if (!cacheCellValid || tx != cacheCellX || ty != cacheCellY)
                                {
                                    ::pip3D::detail::lmSampleNearest(lmMemo, lmX_fixed, lmY_fixed, lmMaxX, lmMaxY, lr, lg, lb);
                                    cacheCellX = tx;
]==]
[==[                        {
                            const uint16_t d = static_cast<uint16_t>(z_val >> 14);
                            const uint16_t curr = *zb & Z_DEPTH_MASK;
                            if (d > curr)
                            {
                                *zb = d;
                                const int16_t px_x = cur_x + i;
                                const float invQ = sampleInvQ(px_x);
                                uint32_t tr, tg, tb;
                                if constexpr (kTextured)
                                {
                                    const uint16_t texColor = fetchTexel(px_x, invQ);
                                    tr = (texColor >> 11) & 0x1F;
                                    tg = (texColor >> 5) & 0x3F;
                                    tb = texColor & 0x1F;
                                }
                                else
                                {
                                    tr = sr;
                                    tg = sg;
                                    tb = sb;
                                }
                                uint32_t lr, lg, lb;
                                sampleLightmap(px_x, invQ, lmX_fixed, lmY_fixed);
                                const int32_t tx = lmX_fixed >> 16;
                                const int32_t ty = lmY_fixed >> 16;
                                if (!cacheCellValid || tx != cacheCellX || ty != cacheCellY)
                                {
                                    ::pip3D::detail::lmSampleNearest(lmMemo, lmX_fixed, lmY_fixed, lmMaxX, lmMaxY, lr, lg, lb);
                                    cacheCellX = tx;
]==] content "${content}")
string(REPLACE [==[                                if (fogEnabled)
                                    *fb = foggedColor(litColor, d, fogColorRb, fogColorG, fogColor);
                                else
                                    *fb = litColor;
                            }
                            z_val += z_step;
                            if constexpr (kTextured)
                            {
                                u_fixed += du_fixed;
                                v_fixed += dv_fixed;
                            }
                            lmX_fixed += lmStepX;
                            lmY_fixed += lmStepY;
                            ++zb;
                            ++fb;
                        }
                    }

                    q = next_q;
                    u_over_z = next_u_over_z;
                    v_over_z = next_v_over_z;
                    mu_over_z = next_mu_over_z;
                    mv_over_z = next_mv_over_z;
                    u = next_u;
                    v = next_v;
                    mu = next_mu;
                    mv = next_mv;

                    cur_x += step;
                    count -= step;
                }
            };

]==]
[==[                                if (fogEnabled)
                                    *fb = foggedColor(litColor, d, fogColorRb, fogColorG, fogColor);
                                else
                                    *fb = litColor;
                            }
                            z_val += z_step;
                            ++zb;
                            ++fb;
                        }
                    }

                    q = next_q;
                    u_over_z = next_u_over_z;
                    v_over_z = next_v_over_z;
                    u = next_u;
                    v = next_v;

                    cur_x += step;
                    count -= step;
                }
            };

]==] content "${content}")
blit3d_require_perspective_hash("${content}" e1955980aaf9567440286a1f41d77ec71e67ecf3e550811b3f2db4d88b14d612 "Lightmap.hpp output")
file(WRITE "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Lightmap.hpp" "${content}")
