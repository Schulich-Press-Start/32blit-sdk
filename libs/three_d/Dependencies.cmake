include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

# Standard FetchContent overrides take repository roots, including existing eval
# checkouts: FETCHCONTENT_SOURCE_DIR_PIP3D and FETCHCONTENT_SOURCE_DIR_PIPCORE.
# SOURCE_SUBDIR deliberately does not exist: upstream CMake registers ESP-IDF
# components and runs asset prebuilds. We compile our explicit source list only.
FetchContent_Declare(pip3d
    URL https://codeload.github.com/pisppus/Pip3D/tar.gz/498ceee4b8a5f0384d6d6cf3e2508d288dc47393
    URL_HASH SHA256=bc15fe067aee6cded2850b83bfe20c3a7ac262a7a743a229cbf6bd82305b7ea9
    SOURCE_SUBDIR _blit3d_no_upstream_cmake)
FetchContent_Declare(pipcore
    URL https://codeload.github.com/pisppus/PipCore/tar.gz/9759d18f6f24c32711ca8d9f63d507a782a3ba09
    URL_HASH SHA256=cfbc50c1b00600dde9e433d2a4e099f17d062ee7a971eabd77b69b1d916a3fc1
    SOURCE_SUBDIR _blit3d_no_upstream_cmake)
FetchContent_MakeAvailable(pip3d pipcore)

set(blit3d_pip_root "${pip3d_SOURCE_DIR}/Pip3D")
set(blit3d_pipcore_public "${pipcore_SOURCE_DIR}/PipCore/Public")
if(NOT EXISTS "${blit3d_pip_root}/Rendering/Renderer.cpp" OR
   NOT EXISTS "${blit3d_pipcore_public}/Display.hpp" OR
   NOT EXISTS "${blit3d_pipcore_public}/Platform.hpp")
    message(FATAL_ERROR "Blit3D dependency overrides must point to Pip3D and PipCore repository roots")
endif()

# Only the display/platform contracts and their shared configuration are used;
# no PipCore runtime, driver, audio, or desktop implementation is compiled.
set(blit3d_pipcore_include "${CMAKE_CURRENT_BINARY_DIR}/private/pipcore")
file(MAKE_DIRECTORY "${blit3d_pipcore_include}")
foreach(header IN ITEMS Config.hpp Display.hpp Platform.hpp)
    configure_file("${blit3d_pipcore_public}/${header}"
        "${blit3d_pipcore_include}/${header}" COPYONLY)
endforeach()

# Versioned Textured.hpp fix against Pip3D 498ceee4. Interpolate normalized
# Gouraud lighting in RGB565 channel units (31/63/31), including the missing Y
# gradient. Only this copied private header changes; vendor checkouts remain
# untouched. Accept the exact patched eval header as well as pinned upstream.
# Normalizing CRLF permits ordinary Windows Git checkouts without loosening the
# patch's source identity. Unexpected shader revisions are rejected, not guessed.
set(blit3d_shader_source "${blit3d_pip_root}/Rendering/Pipeline/Rasterizer/Textured.hpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${blit3d_shader_source}")
file(READ "${blit3d_shader_source}" blit3d_shader)
string(REPLACE "\r\n" "\n" blit3d_shader "${blit3d_shader}")
string(SHA256 blit3d_shader_hash "${blit3d_shader}")
set(blit3d_shader_upstream_hash 4e3becdb54f3808ee59e7f55d8989b4da74bc1d23a5aff8ea334a54ea6e44710)
# Canonical LF bytes: the eval checkout's raw CRLF hash is ad00f72b..., but
# both comparison and generated output use normalized LF, whose hash is below.
set(blit3d_shader_patched_hash efc9a9da4c9d5239da5ab6e98223a77be511633549fc84ebe0863143a2b64e06)
if(blit3d_shader_hash STREQUAL blit3d_shader_upstream_hash)
    string(REPLACE
        "            float dlr_dx = 0.0f, dlg_dx = 0.0f, dlb_dx = 0.0f;"
        "            float dlr_dx = 0.0f, dlg_dx = 0.0f, dlb_dx = 0.0f;\n            float dlr_dy = 0.0f, dlg_dy = 0.0f, dlb_dy = 0.0f;"
        blit3d_shader "${blit3d_shader}")
    string(REPLACE
        "                dlb_dx = (dl_b02 * dy12 - dy02 * dl_b12) * invDet;"
        "                dlb_dx = (dl_b02 * dy12 - dy02 * dl_b12) * invDet;\n                dlr_dy = (dx02 * dl_r12 - dl_r02 * dx12) * invDet;\n                dlg_dy = (dx02 * dl_g12 - dl_g02 * dx12) * invDet;\n                dlb_dy = (dx02 * dl_b12 - dl_b02 * dx12) * invDet;"
        blit3d_shader "${blit3d_shader}")
    foreach(channel IN ITEMS r g b)
        if(channel STREQUAL "g")
            set(scale 63)
        else()
            set(scale 31)
        endif()
        string(REPLACE
            "                l${channel}_step = static_cast<int32_t>(dl${channel}_dx * 65536.0f);"
            "                l${channel}_step = static_cast<int32_t>(dl${channel}_dx * (${scale}.0f * 65536.0f));"
            blit3d_shader "${blit3d_shader}")
        string(REPLACE
            "                        l${channel}_cur = static_cast<int32_t>((l${channel}2 + dl${channel}_dx * px) * 65536.0f);"
            "                        l${channel}_cur = static_cast<int32_t>((l${channel}2 + dl${channel}_dx * px + dl${channel}_dy * dy_factor) * (${scale}.0f * 65536.0f));"
            blit3d_shader "${blit3d_shader}")
    endforeach()
    string(SHA256 blit3d_shader_hash "${blit3d_shader}")
endif()
if(NOT blit3d_shader_hash STREQUAL blit3d_shader_patched_hash)
    message(FATAL_ERROR "Blit3D requires the pinned Pip3D Textured.hpp or its exact versioned 32blit lighting patch; found SHA256=${blit3d_shader_hash}")
endif()
# Compose adaptations in staging; only changed final bytes reach compiler inputs.
set(blit3d_patched_include "${CMAKE_CURRENT_BINARY_DIR}/private/pip3d-staging")
file(MAKE_DIRECTORY "${blit3d_patched_include}/Rendering/Pipeline/Rasterizer")
configure_file("${CMAKE_CURRENT_LIST_DIR}/raster_math.hpp"
    "${blit3d_patched_include}/BlitRasterMath.hpp" COPYONLY)

# Projection stays independent of the fixed framebuffer/raster/band profile.
include("${CMAKE_CURRENT_LIST_DIR}/ProjectionAspect498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/MeshProjection498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/AffineTransform498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Physics498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Billboard498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/TexturedSpan498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/RasterSafety498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/ThreadState498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/RenderModes498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/MeshFilter498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/VertexColor498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/RasterSpans498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/RasterProfile498ceee4.cmake")

include("${CMAKE_CURRENT_LIST_DIR}/TexturePerspective498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/MeshCutout498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/Occlusion498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/TriangleSetup498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/TextureLevels498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/MetalReflection498ceee4.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/FlatCamera498ceee4.cmake")

set(blit3d_final_include "${CMAKE_CURRENT_BINARY_DIR}/private/pip3d")
file(GLOB_RECURSE blit3d_overlay_files RELATIVE "${blit3d_patched_include}"
    "${blit3d_patched_include}/*")
foreach(relative IN LISTS blit3d_overlay_files)
    get_filename_component(directory "${blit3d_final_include}/${relative}" DIRECTORY)
    file(MAKE_DIRECTORY "${directory}")
    configure_file("${blit3d_patched_include}/${relative}"
        "${blit3d_final_include}/${relative}" COPYONLY)
endforeach()
foreach(variable IN ITEMS blit3d_physics_world_source blit3d_mesh_draw_cache_source blit3d_mesh_pipeline_source)
    string(REPLACE "${blit3d_patched_include}/" "${blit3d_final_include}/"
        ${variable} "${${variable}}")
endforeach()
set(blit3d_patched_include "${blit3d_final_include}")
