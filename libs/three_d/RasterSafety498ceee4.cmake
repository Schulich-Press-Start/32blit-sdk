# Pip3D 498ceee4 patch: upstream signed 16.16 edge slopes overflow on shallow screen-bounded edges.
# When the Pip3D pin changes, re-check the bug upstream, then re-derive the patch and its SHA256 pins (docs/3DPerformance.md).
# Pinned Pip3D mesh scan conversion uses signed 16.16 edge slopes. Even a
# screen-bounded 480-pixel edge with <1/64 row of rise exceeds that range.
# Keep native shading/depth/span loops, but accumulate edges as floats and clip
# before narrowing to screen coordinates. Vendor files are never modified.
function(blit3d_adapt_raster_edges relative content expected_hash)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 source_hash "${content}")
    if(NOT source_hash STREQUAL expected_hash)
        message(FATAL_ERROR "Blit3D raster safety requires pinned ${relative}; found normalized SHA256=${source_hash}")
    endif()
    if(relative STREQUAL "Textured.hpp")
        string(REPLACE "const int32_t step_" "const float step_" content "${content}")
        string(REPLACE "static_cast<int32_t>(((x2 - x0) / dy02_val) * 65536.0f)" "((x2 - x0) / dy02_val)" content "${content}")
        string(REPLACE "static_cast<int32_t>(((x1 - x0) / dy01_val) * 65536.0f)" "((x1 - x0) / dy01_val)" content "${content}")
        string(REPLACE "static_cast<int32_t>(((x2 - x1) / dy12_val) * 65536.0f)" "((x2 - x1) / dy12_val)" content "${content}")
        foreach(edge IN ITEMS 02 01 12 02_bottom)
            string(REPLACE "int32_t x${edge}_fixed =" "float x${edge}_fixed =" content "${content}")
        endforeach()
        foreach(expression IN ITEMS "x0 + slope_02 * dy_init" "x0 + slope_01 * dy_init" "x1 + slope_12 * dy_init_bottom" "x0 + slope_02 * dy_init_long")
            string(REPLACE "static_cast<int32_t>((${expression}) * 65536.0f)" "(${expression})" content "${content}")
        endforeach()
        string(REPLACE "int32_t xl =" "float xl =" content "${content}")
        string(REPLACE "int32_t xr =" "float xr =" content "${content}")
        string(REPLACE
            "static_cast<int16_t>((xl + 32767) >> 16)"
            "static_cast<int16_t>(ceilf(std::clamp(xl - 0.5f, 0.0f, float(width))))"
            content "${content}")
        string(REPLACE
            "static_cast<int16_t>((xr - 32769) >> 16)"
            "static_cast<int16_t>(ceilf(std::clamp(xr - 0.5f, 0.0f, float(width)))) - 1"
            content "${content}")
        foreach(edge IN ITEMS 02 01 12 02_bottom)
            string(REPLACE "x${edge}_fixed" "x${edge}_edge" content "${content}")
        endforeach()
    elseif(relative STREQUAL "Smooth.hpp")
        string(REPLACE "#include <cstdint>" "#include <algorithm>\n#include <cmath>\n#include <cstdint>" content "${content}")
        foreach(variable IN ITEMS leftX rightX dx_dy_A dx_dy_B)
            string(REPLACE
                "int32_t ${variable}_fixed = static_cast<int32_t>(${variable} * 65536.0f);"
                "float ${variable}_edge = ${variable};"
                content "${content}")
            string(REPLACE "${variable}_fixed" "${variable}_edge" content "${content}")
        endforeach()
        string(REPLACE
            "static_cast<int16_t>((leftX_edge + 65535) >> 16)"
            "static_cast<int16_t>(ceilf(std::clamp(leftX_edge, 0.0f, float(params.width))))"
            content "${content}")
        string(REPLACE
            "static_cast<int16_t>((rightX_edge + 65535) >> 16)"
            "static_cast<int16_t>(ceilf(std::clamp(rightX_edge, 0.0f, float(params.width))))"
            content "${content}")
        # Widen the whole interpolation contract, not just its first multiply:
        # triangle origins/gradients, unrolled multiples, rows, spans and shader
        # attributes must all retain cancellation before their final conversion.
        string(FIND "${content}" "        struct SmoothShader" shader_start)
        string(SUBSTRING "${content}" 0 ${shader_start} interpolation)
        string(SUBSTRING "${content}" ${shader_start} -1 shaders)
        string(REPLACE "int32_t" "::sdk::raster_detail::interpolated_fixed"
            interpolation "${interpolation}")
        # Bayer values are not interpolated; keep their native shader argument.
        string(REPLACE "const ::sdk::raster_detail::interpolated_fixed bayer" "const int32_t bayer"
            interpolation "${interpolation}")
        string(REPLACE "            PIP3D_FORCE_INLINE uint16_t operator()("
            "            template <typename Fixed>\n            PIP3D_FORCE_INLINE uint16_t operator()("
            shaders "${shaders}")
        string(REPLACE "            PIP3D_NOINLINE_HOT IRAM_ATTR uint16_t operator()("
            "            template <typename Fixed>\n            PIP3D_NOINLINE_HOT IRAM_ATTR uint16_t operator()("
            shaders "${shaders}")
        string(REPLACE "const int32_t *PIP3D_RESTRICT attrs" "const Fixed *PIP3D_RESTRICT attrs"
            shaders "${shaders}")
        foreach(channel IN ITEMS r g b)
            string(REPLACE "int32_t ${channel} = (attrs" "Fixed ${channel} = (attrs"
                shaders "${shaders}")
        endforeach()
        # One shared half kernel, specialized only by proven arithmetic width.
        # Plane preparation and affine cancellation stay wide in both paths.
        string(FIND "${interpolation}" "        template <typename Shader, int N_ATTRS>\n        PIP3D_NOINLINE_HOT" half_start)
        string(FIND "${interpolation}" "        template <typename Shader, int N_ATTRS>\n        PIP3D_FORCE_INLINE static bool fillTriangleInterpolatedN" triangle_start)
        math(EXPR half_length "${triangle_start} - ${half_start}")
        string(SUBSTRING "${interpolation}" 0 ${half_start} params_decl)
        string(SUBSTRING "${interpolation}" ${half_start} ${half_length} half)
        string(SUBSTRING "${interpolation}" ${triangle_start} -1 triangle)
        string(REPLACE "template <typename Shader, int N_ATTRS>" "template <typename Fixed, typename Shader, int N_ATTRS>" half "${half}")
        string(REPLACE "fillInterpolatedHalfN(" "fillInterpolatedHalfTypedN(" half "${half}")
        string(REPLACE "::sdk::raster_detail::interpolated_fixed" "Fixed" half "${half}")
        string(REPLACE "z_row_fixed + dz_dx * xStart"
            "static_cast<Fixed>(::sdk::raster_detail::interpolated_fixed(z_row_fixed) + params.dz_dx_fixed * xStart)" half "${half}")
        string(REPLACE "a_row_fixed[i] + da_dx_local[i] * xStart"
            "static_cast<Fixed>(::sdk::raster_detail::interpolated_fixed(a_row_fixed[i]) + params.da_dx_fixed[i] * xStart)" half "${half}")
        set(dispatch [=[        template <typename Shader, int N_ATTRS>
        PIP3D_FORCE_INLINE static void fillInterpolatedHalfN(
            float xa0, float ya0, float xa1, float ya1,
            float xb0, float yb0, float xb1, float yb1,
            int endYExclusive,
            ::sdk::raster_detail::interpolated_fixed z_start_fixed_base,
            const ::sdk::raster_detail::interpolated_fixed *PIP3D_RESTRICT a_start_fixed_base,
            int clampStartY, const InterpolatedParamsN<Shader, N_ATTRS> &params) noexcept
        {
            const int rows = std::min(endYExclusive, int(params.height)) - clampStartY;
            if (rows <= 0) return;
            bool narrow = ::sdk::raster_detail::plane_fits_i32(
                z_start_fixed_base, params.dz_dx_fixed, params.dz_dy_fixed, params.width, rows);
            for (int i = 0; narrow && i < N_ATTRS; ++i)
                narrow = ::sdk::raster_detail::plane_fits_i32(
                    a_start_fixed_base[i], params.da_dx_fixed[i], params.da_dy_fixed[i], params.width, rows, 960);
            if (narrow)
            {
                alignas(16) int32_t attrs[N_ATTRS];
                for (int i = 0; i < N_ATTRS; ++i) attrs[i] = static_cast<int32_t>(a_start_fixed_base[i]);
                fillInterpolatedHalfTypedN<int32_t, Shader, N_ATTRS>(
                    xa0, ya0, xa1, ya1, xb0, yb0, xb1, yb1, endYExclusive,
                    static_cast<int32_t>(z_start_fixed_base), attrs, clampStartY, params);
            }
            else
                fillInterpolatedHalfTypedN<::sdk::raster_detail::interpolated_fixed, Shader, N_ATTRS>(
                    xa0, ya0, xa1, ya1, xb0, yb0, xb1, yb1, endYExclusive,
                    z_start_fixed_base, a_start_fixed_base, clampStartY, params);
        }

]=])
        set(interpolation "${params_decl}${half}${dispatch}${triangle}")
        set(content "${interpolation}${shaders}")
        foreach(vertex IN ITEMS y0 y1 y2)
            string(REPLACE "fastCeilNonNeg(${vertex} - 0.5f)"
                "::sdk::raster_detail::clipped_ceil(${vertex} - 0.5f, height)"
                content "${content}")
        endforeach()
    endif()
    if(relative STREQUAL "Textured.hpp")
        blit3d_specialize_textured_span("${content}" content)
    endif()
    # The clipped values fit screen-sized integers. Preserve ceil coverage
    # without calling libm for every span boundary on ARM.
    string(REPLACE "#pragma once" "#pragma once\n#include \"BlitRasterMath.hpp\"" content "${content}")
    foreach(expression IN ITEMS "xl - 0.5f" "xr - 0.5f" "leftX_edge" "rightX_edge")
        foreach(bound IN ITEMS "width" "params.width")
            string(REPLACE "ceilf(std::clamp(${expression}, 0.0f, float(${bound})))"
                "::sdk::raster_detail::clipped_ceil(${expression}, ${bound})" content "${content}")
        endforeach()
    endforeach()
    if(relative STREQUAL "Smooth.hpp")
        string(SHA256 patched_hash "${content}")
        if(NOT patched_hash STREQUAL 42acd095508f9b11b527362333ecc1b6df58aa956bd5fdb04eeee3af2f886968)
            message(FATAL_ERROR "Blit3D versioned Smooth safety patch failed; normalized SHA256=${patched_hash}")
        endif()
    endif()
    set(output "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer/${relative}")
    if(EXISTS "${output}")
        file(READ "${output}" existing)
        if(existing STREQUAL content)
            return()
        endif()
    endif()
    file(WRITE "${output}" "${content}")
endfunction()

# Textured.hpp has already passed the pinned lighting adaptation above.
blit3d_adapt_raster_edges("Textured.hpp" "${blit3d_shader}"
    efc9a9da4c9d5239da5ab6e98223a77be511633549fc84ebe0863143a2b64e06)
set(blit3d_smooth_source "${blit3d_pip_root}/Rendering/Pipeline/Rasterizer/Smooth.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${blit3d_smooth_source}")
file(READ "${blit3d_smooth_source}" blit3d_smooth)
blit3d_adapt_raster_edges("Smooth.hpp" "${blit3d_smooth}"
    739c2eca9b37b896299d1f2d9c5963c7a5bfe311042cfdf2fc5e13d09d52258c)
