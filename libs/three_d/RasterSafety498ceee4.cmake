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
