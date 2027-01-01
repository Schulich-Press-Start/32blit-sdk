# Pip3D 498ceee4 patch: upstream billboards write alpha depth and only map the whole texture.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Adapt the implemented inline rasterizer; the Effects.cpp convenience wrapper
# writes alpha depth and only provides whole-texture UV. Keep the checkout
# untouched. CPU clip/atlas preparation is owned by the SDK renderer.
set(blit3d_billboard_source "${blit3d_pip_root}/Rendering/Pipeline/Rasterizer/Billboard.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${blit3d_billboard_source}")
file(READ "${blit3d_billboard_source}" blit3d_billboard)
string(REPLACE "\r\n" "\n" blit3d_billboard "${blit3d_billboard}")
string(SHA256 blit3d_billboard_hash "${blit3d_billboard}")
if(NOT blit3d_billboard_hash STREQUAL "acd8c46eee32496cc2d0e3a5dc42434e19764d105985eaa1134ff44a7529e6e3")
    message(FATAL_ERROR "Blit3D billboards require pinned Pip3D Rasterizer/Billboard.hpp; found ${blit3d_billboard_hash}")
endif()
configure_file("${CMAKE_CURRENT_LIST_DIR}/pixel_art_sampling.hpp"
    "${blit3d_patched_include}/BlitPixelArtSampling.hpp" COPYONLY)
configure_file("${CMAKE_CURRENT_LIST_DIR}/detail/billboard_span.hpp"
    "${blit3d_patched_include}/BlitBillboardSpan.hpp" COPYONLY)
string(REPLACE "#include <cstdint>" "#include <cstdint>\n#include \"BlitBillboardSpan.hpp\""
    blit3d_billboard "${blit3d_billboard}")
string(REPLACE "            const DisplayConfig &cfg)" [=[            const DisplayConfig &cfg,
            const uint8_t *alphaPlane = nullptr,
            uint8_t alphaCutoff = 128,
            uint16_t sourceX = 0, uint16_t sourceY = 0,
            uint16_t sourceWidth = 0, uint16_t sourceHeight = 0,
            bool pixelArtSampling = false)]=]
    blit3d_billboard "${blit3d_billboard}")
# Reciprocal depth gradients can exceed the fixed-point step range for a thin
# clipped triangle. Calculate bounded depth at each covered pixel instead.
string(REPLACE "            const int32_t z_step = static_cast<int32_t>(dz_dx_scaled * 16384.0f);" "" blit3d_billboard "${blit3d_billboard}")
string(REPLACE "                int32_t z_val = static_cast<int32_t>(z_scaled_start * 16384.0f);" "" blit3d_billboard "${blit3d_billboard}")
# The span helper draws every triangle the SDK submits in practice. The loop below handles the rest:
# fog, light that varies over the triangle, blending that writes depth, and perspective outside the
# helper's limits. Both give the same pixels.
set(blit3d_span_setup [=[            namespace spans = ::sdk::billboard_span_detail;
            const bool blends = blendMode == BB_BLEND_ALPHA;
            spans::Surface surface{};
            spans::Draw drawPlainSpan = nullptr;
            if (flatLight && !fogEnabled && (blends ? !writeZ : blendMode == BB_BLEND_CUTOUT))
            {
                surface.q_dx = dq_dx, surface.u_dx = duoz_dx, surface.v_dx = dvoz_dx;
                surface.q_dy = dq_dy, surface.u_dy = duoz_dy, surface.v_dy = dvoz_dy;
                surface.depth_dx = dz_dx_scaled, surface.x_origin = x2;
                surface.pixels = texData, surface.alpha = alphaPlane, surface.shift = texShiftU;
                surface.min_u = sourceX, surface.min_v = sourceY;
                surface.max_u = sourceWidth ? sourceX + sourceWidth - 1 : int(texMaskU);
                surface.max_v = sourceHeight ? sourceY + sourceHeight - 1 : int(texMaskV);
                surface.red = uint8_t(flatR5), surface.green = uint8_t(flatG6), surface.blue = uint8_t(flatB5);
                surface.opacity = alphaByte, surface.cutoff = alphaCutoff;
                const float left = std::max(std::min({x0, x1, x2}), 0.0f), right = std::min(std::max({x0, x1, x2}), float(width));
                const float top = std::max(y0, 0.0f), bottom = std::min(y2, float(height));
                const float px = (left + right) * 0.5f - x2, py = (top + bottom) * 0.5f - y2;
                if (spans::prepare(surface, blends, q2 + py * dq_dy + px * dq_dx, uoz2 + py * duoz_dy + px * duoz_dx,
                                   voz2 + py * dvoz_dy + px * dvoz_dx, (right - left) * 0.5f, (bottom - top) * 0.5f))
                {
                    if (surface.lowest_alpha > 255)
                        return true;
                    drawPlainSpan = spans::select(blends, pixelArtSampling);
                }
            }

]=])
string(REPLACE "            auto drawSpan = [&]" "${blit3d_span_setup}            auto drawSpan = [&]"
    blit3d_billboard "${blit3d_billboard}")
string(FIND "${blit3d_billboard}" "                for (int16_t x = x_start; x <= x_end; ++x)" blit3d_pixel_start)
string(FIND "${blit3d_billboard}" "            };" blit3d_pixel_end)
if(blit3d_pixel_start LESS 0 OR blit3d_pixel_end LESS blit3d_pixel_start OR
   NOT blit3d_billboard MATCHES "spans::prepare")
    message(FATAL_ERROR "Pinned billboard pixel-loop anchors missing")
endif()
string(SUBSTRING "${blit3d_billboard}" 0 ${blit3d_pixel_start} blit3d_billboard_prefix)
string(SUBSTRING "${blit3d_billboard}" ${blit3d_pixel_end} -1 blit3d_billboard_suffix)
set(blit3d_pixel_loop [=[                if (drawPlainSpan)
                {
                    const spans::Span span{q, uoz, voz, z_dy_term, x_start, x_end - x_start + 1, zb, fb, width - x_start};
                    if (surface.regular || spans::regular_span(surface, span))
                    {
                        drawPlainSpan(surface, span);
                        return;
                    }
                }
                const int minU = sourceX, minV = sourceY;
                const int maxU = sourceWidth ? sourceX + sourceWidth - 1 : int(texMaskU);
                const int maxV = sourceHeight ? sourceY + sourceHeight - 1 : int(texMaskV);
                for (int16_t x = x_start; x <= x_end; ++x)
                {
                    if (q > 0.0f && std::isfinite(q))
                    {
                        const float invQ = 1.0f / q;
                        const float sampleU = uoz * invQ, sampleV = voz * invQ;
                        if (std::isfinite(sampleU) && std::isfinite(sampleV))
                        {
                            uint16_t texel;
                            uint32_t textureAlpha;
                            if (pixelArtSampling)
                            {
                                // Exact local UV footprint; no full-frame supersampling.
                                const float footprintU = std::clamp(
                                    std::fabs((duoz_dx - sampleU * dq_dx) * invQ) +
                                    std::fabs((duoz_dy - sampleU * dq_dy) * invQ), 1e-6f, 1.0f);
                                const float footprintV = std::clamp(
                                    std::fabs((dvoz_dx - sampleV * dq_dx) * invQ) +
                                    std::fabs((dvoz_dy - sampleV * dq_dy) * invQ), 1e-6f, 1.0f);
                                const auto filtered = sdk::pixel_art_detail::sample(
                                    texData, alphaPlane, uint16_t(1u << texShiftU),
                                    minU, minV, maxU, maxV, sampleU, sampleV, footprintU, footprintV);
                                texel = filtered.color;
                                textureAlpha = filtered.alpha;
                            }
                            else
                            {
                                // Atlas rectangles clamp rather than wrap at their edges.
                                const int tu = int(std::floor(std::clamp(sampleU, float(minU), float(maxU))));
                                const int tv = int(std::floor(std::clamp(sampleV, float(minV), float(maxV))));
                                const size_t texIndex = (size_t(tv) << texShiftU) | size_t(tu);
                                texel = texData[texIndex];
                                textureAlpha = alphaPlane ? alphaPlane[texIndex] : 255u;
                            }
                            const uint32_t coverage = (textureAlpha * alphaByte + 127u) / 255u;
                            const float depth = z_dy_term + (float(x) + 0.5f - x2) * dz_dx_scaled;
                            const uint16_t d = uint16_t(std::clamp(depth, 0.0f, float(Z_DEPTH_MAX)));
                            if (coverage && (blendMode != BB_BLEND_CUTOUT || coverage >= alphaCutoff) && d > (*zb & Z_DEPTH_MASK))
                            {
                                // White is an identity tint, unlike upstream's /32,/64.
                                const uint32_t rLight = flatLight ? flatR5 : uint32_t(std::clamp<int32_t>(lr_cur >> 16, 0, 31));
                                const uint32_t gLight = flatLight ? flatG6 : uint32_t(std::clamp<int32_t>(lg_cur >> 16, 0, 63));
                                const uint32_t bLight = flatLight ? flatB5 : uint32_t(std::clamp<int32_t>(lb_cur >> 16, 0, 31));
                                uint16_t lit = uint16_t(((((texel >> 11) & 31u) * rLight + 15u) / 31u) << 11 |
                                    ((((texel >> 5) & 63u) * gLight + 31u) / 63u) << 5 |
                                    (((texel & 31u) * bLight + 15u) / 31u));
                                if (fogEnabled) lit = foggedColor(lit, d, fogColorRb, fogColorG, fogColor);
                                if (blendMode == BB_BLEND_ALPHA)
                                {
                                    const uint32_t dst = *fb, inverse = 255u - coverage;
                                    const uint32_t r = (((dst >> 11) & 31u) * inverse + ((lit >> 11) & 31u) * coverage + 127u) / 255u;
                                    const uint32_t g = (((dst >> 5) & 63u) * inverse + ((lit >> 5) & 63u) * coverage + 127u) / 255u;
                                    const uint32_t b = ((dst & 31u) * inverse + (lit & 31u) * coverage + 127u) / 255u;
                                    *fb = uint16_t((r << 11) | (g << 5) | b);
                                    if (writeZ) *zb = d;
                                }
                                else { *fb = lit; *zb = d; }
                            }
                        }
                    }
                    q += dq_dx; uoz += duoz_dx; voz += dvoz_dx;
                    if (!flatLight) { lr_cur += lr_step; lg_cur += lg_step; lb_cur += lb_step; }
                    ++zb; ++fb;
                }
]=])
set(blit3d_billboard "${blit3d_billboard_prefix}${blit3d_pixel_loop}${blit3d_billboard_suffix}")
# Keep native scan conversion, but floating edge accumulators avoid overflow on
# almost-horizontal triangles. Consistent half-open pixel-center spans prevent
# double blending along the shared diagonal or edges created by clipping.
foreach(edge IN ITEMS 02 01 12)
    string(REPLACE "const int32_t step${edge} =" "const float step${edge} =" blit3d_billboard "${blit3d_billboard}")
endforeach()
string(REPLACE "static_cast<int32_t>(((x2 - x0) / dy02_val) * 65536.0f)" "((x2 - x0) / dy02_val)" blit3d_billboard "${blit3d_billboard}")
string(REPLACE "static_cast<int32_t>(((x1 - x0) / dy01_val) * 65536.0f)" "((x1 - x0) / dy01_val)" blit3d_billboard "${blit3d_billboard}")
string(REPLACE "static_cast<int32_t>(((x2 - x1) / dy12_val) * 65536.0f)" "((x2 - x1) / dy12_val)" blit3d_billboard "${blit3d_billboard}")
foreach(edge IN ITEMS 02 01 12 02b)
    string(REPLACE "int32_t x${edge} =" "float x${edge} =" blit3d_billboard "${blit3d_billboard}")
endforeach()
string(REPLACE "static_cast<int32_t>((x0 + slope02 * dyInitA) * 65536.0f)" "(x0 + slope02 * dyInitA)" blit3d_billboard "${blit3d_billboard}")
string(REPLACE "static_cast<int32_t>((x0 + slope01 * dyInitA) * 65536.0f)" "(x0 + slope01 * dyInitA)" blit3d_billboard "${blit3d_billboard}")
string(REPLACE "static_cast<int32_t>((x1 + slope12 * dyInitB) * 65536.0f)" "(x1 + slope12 * dyInitB)" blit3d_billboard "${blit3d_billboard}")
string(REPLACE "static_cast<int32_t>((x0 + slope02 * dyInitBlong) * 65536.0f)" "(x0 + slope02 * dyInitBlong)" blit3d_billboard "${blit3d_billboard}")
foreach(pair IN ITEMS "02,01" "02b,12")
    string(REPLACE "," ";" edges "${pair}")
    list(GET edges 0 a)
    list(GET edges 1 b)
    set(old "                    int16_t xs = static_cast<int16_t>((x${a} + 32767) >> 16);\n                    int16_t xe = static_cast<int16_t>((x${b} - 32769) >> 16);\n                    if (xs > xe)\n                        std::swap(xs, xe);")
    set(new "                    int16_t xs = int16_t(ceilf(std::min(x${a}, x${b}) - 0.5f));\n                    int16_t xe = int16_t(ceilf(std::max(x${a}, x${b}) - 0.5f)) - 1;")
    string(REPLACE "${old}" "${new}" blit3d_billboard "${blit3d_billboard}")
endforeach()
set(blit3d_billboard_output "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/Billboard.hpp")
set(blit3d_billboard_write TRUE)
if(EXISTS "${blit3d_billboard_output}")
    file(READ "${blit3d_billboard_output}" blit3d_existing_billboard)
    if(blit3d_existing_billboard STREQUAL blit3d_billboard)
        set(blit3d_billboard_write FALSE)
    endif()
endif()
if(blit3d_billboard_write)
    file(WRITE "${blit3d_billboard_output}" "${blit3d_billboard}")
endif()
