if(CMAKE_VERSION VERSION_LESS 3.21)
    message(FATAL_ERROR "Blit3D requires CMake 3.21 or later")
endif()
if(NOT TARGET BlitEngine)
    message(FATAL_ERROR "Load Blit3D with find_package(32BLIT CONFIG REQUIRED COMPONENTS ThreeD), or add it after BlitEngine")
endif()
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(MSVC|GNU|Clang|AppleClang)$")
    message(FATAL_ERROR "Blit3D supports only MSVC, GCC, and Clang C++20 implementation compilers")
endif()
if(NOT "cxx_std_20" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
    message(FATAL_ERROR "Blit3D's private Pip3D implementation requires compiler support for C++20")
endif()
if(ESP_PLATFORM OR ESP32 OR ARDUINO_ARCH_ESP32 OR PIP3D_PC OR IDF_TARGET)
    message(FATAL_ERROR "Blit3D supports only the non-ESP32, non-simulator Pip3D profile")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/RenderProfile.cmake")
set(BLIT3D_WIDTH 160 CACHE STRING "Blit3D screen width (160, 320, 480 or 640)")
set(BLIT3D_HEIGHT 120 CACHE STRING "Blit3D screen height (120, 240, 272 or 480)")
set(BLIT3D_GUARD_BAND 0 CACHE STRING "Blit3D guard band: extra columns rendered on each side of the screen (0, 16 or 32)")
set(BLIT3D_OUTPUT_SCALE 1 CACHE STRING "Blit3D output scale: the screen is this many times the 3D size (1 or 2)")
set(BLIT3D_BANDS 8 CACHE STRING "Blit3D rendering bands (1..32, dividing height, band height >=9)")
set(BLIT3D_RENDER_THREADS 1 CACHE STRING "Blit3D native rendering threads (1 or 2)")
set(BLIT3D_RENDER_WORKER_CPU -1 CACHE STRING "Linux worker CPU index; -1 inherits scheduler placement")
set(BLIT3D_FP_CONTRACT off CACHE STRING "Renderer-target FP contraction: off, fast or on (off keeps span paths bit-identical)")
option(BLIT3D_CPU_PROFILE "Build opt-in native Linux CPU-stage diagnostics" OFF)
option(BLIT3D_RASTER_PROFILE "Build opt-in raster work counters, not performance timings" OFF)
if(BLIT3D_CPU_PROFILE AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "BLIT3D_CPU_PROFILE requires native Linux CPU clocks")
endif()
set_property(CACHE BLIT3D_WIDTH PROPERTY STRINGS 160 320 480 640)
set_property(CACHE BLIT3D_HEIGHT PROPERTY STRINGS 120 240 272 480)
set_property(CACHE BLIT3D_GUARD_BAND PROPERTY STRINGS 0 16 32)
set_property(CACHE BLIT3D_OUTPUT_SCALE PROPERTY STRINGS 1 2)
set_property(CACHE BLIT3D_RENDER_THREADS PROPERTY STRINGS 1 2)
if(NOT BLIT3D_RENDER_THREADS STREQUAL "1" AND NOT BLIT3D_RENDER_THREADS STREQUAL "2")
    message(FATAL_ERROR "BLIT3D_RENDER_THREADS must be 1 or 2")
endif()
if(NOT BLIT3D_RENDER_WORKER_CPU MATCHES "^(-1|0|[1-9][0-9]*)$" OR BLIT3D_RENDER_WORKER_CPU GREATER 1023)
    message(FATAL_ERROR "BLIT3D_RENDER_WORKER_CPU must be -1 or a CPU index from 0 to 1023")
endif()
if(NOT BLIT3D_RENDER_WORKER_CPU STREQUAL "-1" AND
   (NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR NOT BLIT3D_RENDER_THREADS STREQUAL "2"))
    message(FATAL_ERROR "Worker CPU affinity requires native Linux and BLIT3D_RENDER_THREADS=2")
endif()
# Each screen size the build compiles must be a supported profile whose render height (the screen
# plus any guard band) the band count divides.
function(blit3d_check_size width height render_height)
    if(NOT (("${width}" STREQUAL "160" AND "${height}" STREQUAL "120") OR
            ("${width}" STREQUAL "320" AND "${height}" STREQUAL "240") OR
            ("${width}" STREQUAL "480" AND "${height}" STREQUAL "272") OR
            ("${width}" STREQUAL "640" AND "${height}" STREQUAL "480")))
        message(FATAL_ERROR "Blit3D render sizes must be 160x120, 320x240, 480x272 or 640x480; got ${width}x${height}")
    endif()
    math(EXPR band_remainder "${render_height} % ${BLIT3D_BANDS}")
    math(EXPR band_height "${render_height} / ${BLIT3D_BANDS}")
    if(NOT band_remainder EQUAL 0 OR band_height LESS 9)
        # Upstream's exposure sampling reaches floor(3*band_height/4)+2;
        # smaller bands are unsafe. Do not silently change its shader algorithms.
        message(FATAL_ERROR "BLIT3D_BANDS must divide the render height ${render_height} exactly and leave at least 9 rows per band")
    endif()
endfunction()
if(NOT BLIT3D_BANDS MATCHES "^[1-9][0-9]?$" OR BLIT3D_BANDS GREATER 32)
    message(FATAL_ERROR "BLIT3D_BANDS must be an integer from 1 through 32")
endif()
# Games compile one size, BLIT3D_WIDTH x BLIT3D_HEIGHT, as Blit3DPip3D and Blit3D. A program that
# switches size at run time (the editor) instead sets BLIT3D_RENDER_VARIANTS to a list of WIDTHxHEIGHT
# sizes before adding this directory: each size then gets Blit3DPip3D_<size> and Blit3D_<size>, whose
# symbols live in their own namespaces (see render_variant.hpp) so every copy links into one program.
set(blit3d_variants "")
foreach(size IN LISTS BLIT3D_RENDER_VARIANTS)
    if(NOT size MATCHES "^([0-9]+)x([0-9]+)$")
        message(FATAL_ERROR "BLIT3D_RENDER_VARIANTS entries must be WIDTHxHEIGHT; got ${size}")
    endif()
    blit3d_check_size(${CMAKE_MATCH_1} ${CMAKE_MATCH_2} ${CMAKE_MATCH_2})
    list(APPEND blit3d_variants ${size})
endforeach()
# A guard band renders a larger frame than the screen, BLIT3D_GUARD_BAND columns and 3/4 as many
# rows on each side at the same pixel scale, so Reprojection3D has real pixels to warp in at the
# screen's leading edge. Scene3D crops it to the screen.
if(NOT BLIT3D_GUARD_BAND MATCHES "^(0|16|32)$")
    message(FATAL_ERROR "BLIT3D_GUARD_BAND must be 0, 16 or 32")
endif()
if(NOT BLIT3D_GUARD_BAND STREQUAL "0" AND (CMAKE_SYSTEM_NAME STREQUAL "Generic" OR EMSCRIPTEN))
    message(FATAL_ERROR "BLIT3D_GUARD_BAND needs a render thread for 3D reprojection, which 32blit and Emscripten builds do not have; set it to 0")
endif()
if(NOT BLIT3D_GUARD_BAND STREQUAL "0" AND blit3d_variants)
    message(FATAL_ERROR "BLIT3D_GUARD_BAND is for game builds, not with BLIT3D_RENDER_VARIANTS")
endif()
# An output scale of 2 doubles the screen around the same 3D picture, which Scene3D then enlarges
# once; 2D drawing over it gets the full resolution. The doubled size must be a screen the SDK supports.
if(NOT BLIT3D_OUTPUT_SCALE MATCHES "^[12]$")
    message(FATAL_ERROR "BLIT3D_OUTPUT_SCALE must be 1 or 2")
endif()
if(BLIT3D_OUTPUT_SCALE EQUAL 2)
    if(blit3d_variants)
        message(FATAL_ERROR "BLIT3D_OUTPUT_SCALE is for game builds, not with BLIT3D_RENDER_VARIANTS")
    endif()
    if(NOT BLIT3D_WIDTH MATCHES "^(160|320)$")
        message(FATAL_ERROR "BLIT3D_OUTPUT_SCALE=2 needs a 160x120 or 320x240 3D size; got ${BLIT3D_WIDTH}x${BLIT3D_HEIGHT}")
    endif()
    if(NOT BLIT3D_WIDTH EQUAL 160 AND (CMAKE_SYSTEM_NAME STREQUAL "Generic" OR EMSCRIPTEN))
        message(FATAL_ERROR "BLIT3D_OUTPUT_SCALE=2 needs a 640x480 screen here, which 32blit and Emscripten builds do not have; use 160x120 or a scale of 1")
    endif()
endif()
math(EXPR blit3d_render_width "${BLIT3D_WIDTH} + 2 * ${BLIT3D_GUARD_BAND}")
math(EXPR blit3d_render_height "${BLIT3D_HEIGHT} + 3 * ${BLIT3D_GUARD_BAND} / 2")
if(NOT blit3d_variants)
    blit3d_check_size(${BLIT3D_WIDTH} ${BLIT3D_HEIGHT} ${blit3d_render_height})
endif()

include("${CMAKE_CURRENT_LIST_DIR}/Dependencies.cmake")

# The rasterizer is several times slower unoptimized, so MSVC Debug builds optimize
# it too. /O2 is incompatible with Debug's /RTC runtime checks, which only this
# directory drops; game code keeps its full Debug settings and debug information.
set(blit3d_msvc FALSE)
if(MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    set(blit3d_msvc TRUE)
    foreach(flags CMAKE_CXX_FLAGS_DEBUG CMAKE_C_FLAGS_DEBUG)
        string(REGEX REPLACE "(/RTC[1csu]+|/Od|/Ob0)( |$)" "" ${flags} "${${flags}}")
    endforeach()
endif()

# Creates the Pip3D build and the Blit3D wrapper for one render size and the screen it is shown on
# (the same size without a guard band or output scale). A nonempty `variant` names the namespace its symbols live in:
# Blit3D's public sdk declarations through BLIT3D_VARIANT, which consumers inherit, and Pip3D's own
# pip3D/pipcore namespaces through macro renames, so the vendor sources stay unpatched.
function(blit3d_add_targets pip_target target width height screen_width screen_height output_scale variant)
    # The source list is the proven single-threaded evaluation's actual Pip3D list.
    # Neither upstream component registration nor asset prebuilds are invoked.
    add_library(${pip_target} STATIC
        "${blit3d_pip_root}/Core/Jobs.cpp"
        "${blit3d_pip_root}/Debug/Logging.cpp"
        "${blit3d_pip_root}/Debug/Gizmos.cpp"
        "${blit3d_pip_root}/Geometry/Mesh.cpp"
        "${blit3d_pip_root}/Physics/Collision/Raycast.cpp"
        "${blit3d_physics_world_source}"
        "${blit3d_patched_include}/Rendering/Effects.cpp"
        "${blit3d_pip_root}/Rendering/Effects/Exposure.cpp"
        "${blit3d_pip_root}/Rendering/Lighting/Shadow.cpp"
        "${blit3d_mesh_draw_cache_source}"
        "${blit3d_mesh_pipeline_source}"
        "${blit3d_pip_root}/Rendering/Pipeline/Telemetry.cpp"
        "${blit3d_patched_include}/Rendering/Renderer.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/flat_camera.cpp")
    add_library(${target} STATIC three_d.cpp physics_3d.cpp upscale_3d.cpp particles_3d.cpp particle_presets_3d.cpp)
    target_compile_features(${target} PUBLIC cxx_std_17)
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
    target_link_libraries(${target} PRIVATE BlitEngine ${pip_target})
    target_compile_definitions(${target} PRIVATE BLIT3D_RENDER_WORKER_CPU=${BLIT3D_RENDER_WORKER_CPU})
    target_compile_definitions(${target} PRIVATE BLIT3D_CPU_PROFILE=$<BOOL:${BLIT3D_CPU_PROFILE}>)
    if(variant)
        target_compile_definitions(${target} PUBLIC BLIT3D_VARIANT=${variant})
        target_compile_definitions(${pip_target} PRIVATE BLIT3D_VARIANT=${variant})
    endif()
    if(BLIT3D_RENDER_THREADS STREQUAL "2")
        find_package(Threads REQUIRED)
        target_link_libraries(${pip_target} PRIVATE Threads::Threads)
        target_link_libraries(${target} PRIVATE Threads::Threads)
    endif()

    # All vendor headers/macros, private shader/projection adaptations, portability
    # forced include and C++20 remain private. Blit3D consumers require only C++17.
    foreach(library IN ITEMS ${pip_target} ${target})
        target_compile_features(${library} PRIVATE cxx_std_20)
        set_target_properties(${library} PROPERTIES
            CXX_STANDARD 20 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
        target_include_directories(${library} PRIVATE
            "${blit3d_patched_include}" "${blit3d_pip_root}" "${blit3d_pipcore_include}")
        target_compile_definitions(${library} PRIVATE
            BLIT3D_WIDTH=${width} BLIT3D_HEIGHT=${height} BLIT3D_BANDS=${BLIT3D_BANDS}
            BLIT3D_SCREEN_WIDTH=${screen_width} BLIT3D_SCREEN_HEIGHT=${screen_height}
            BLIT3D_OUTPUT_SCALE=${output_scale}
            BLIT3D_RENDER_THREADS=${BLIT3D_RENDER_THREADS}
            BLIT3D_RASTER_PROFILE=$<BOOL:${BLIT3D_RASTER_PROFILE}>
            PIP3D_SCREEN_WIDTH=${width} PIP3D_SCREEN_HEIGHT=${height}
            PIP3D_SCREEN_BAND_COUNT=${BLIT3D_BANDS}
            PIP3D_SIMD=0 PIP3D_TILED_RENDERING=0 PIP3D_ENABLE_LOGGING=0
            PIP3D_ENABLE_GIZMOS=0 PIP3D_ENABLE_DRAW_TELEMETRY=1 PIP3D_DEBUG_DRAW=1)
        if(variant)
            target_compile_definitions(${library} PRIVATE pip3D=pip3D_${variant} pipcore=pipcore_${variant})
        endif()
        if(blit3d_msvc)
            set_target_properties(${library} PROPERTIES MSVC_RUNTIME_CHECKS "")
            target_compile_options(${library} PRIVATE /O2 "/FI${CMAKE_CURRENT_SOURCE_DIR}/compiler_port.hpp")
        else()
            # Contraction off keeps the rasterizer's float triangle setup
            # bit-identical whether or not the NEON span kernels are selected.
            # GCC otherwise contracts different multiply-adds into vfma.f32 for
            # each inlining shape, so the two paths disagree on texel selection
            # and lighting at near-boundary pixels (see docs/3DPerformance.md,
            # "Float contraction and span-path parity"). MSVC's default
            # /fp:precise does not contract, so its branch needs no option.
            target_compile_options(${library} PRIVATE -O3 -fno-math-errno -fno-trapping-math
                -ffp-contract=${BLIT3D_FP_CONTRACT} -include "${CMAKE_CURRENT_SOURCE_DIR}/compiler_port.hpp")
            # On 32-bit ARM, GCC's automatic vectorization of the triangle setup costs 4-20% of a
            # Cortex-A7 frame for the same image. The span kernels use NEON explicitly either way.
            if(CMAKE_SYSTEM_PROCESSOR MATCHES "^arm")
                target_compile_options(${library} PRIVATE -fno-tree-vectorize)
            endif()
        endif()
    endforeach()
endfunction()

if(NOT BLIT3D_FP_CONTRACT MATCHES "^(off|fast|on)$")
    message(FATAL_ERROR "BLIT3D_FP_CONTRACT must be off, fast or on, got '${BLIT3D_FP_CONTRACT}'")
endif()

if(blit3d_variants)
    foreach(size IN LISTS blit3d_variants)
        string(REPLACE "x" ";" dimensions ${size})
        list(GET dimensions 0 width)
        list(GET dimensions 1 height)
        blit3d_add_targets(Blit3DPip3D_${size} Blit3D_${size} ${width} ${height} ${width} ${height} 1 v${size})
    endforeach()
else()
    math(EXPR blit3d_screen_width "${BLIT3D_WIDTH} * ${BLIT3D_OUTPUT_SCALE}")
    math(EXPR blit3d_screen_height "${BLIT3D_HEIGHT} * ${BLIT3D_OUTPUT_SCALE}")
    blit3d_add_targets(Blit3DPip3D Blit3D ${blit3d_render_width} ${blit3d_render_height}
        ${blit3d_screen_width} ${blit3d_screen_height} ${BLIT3D_OUTPUT_SCALE} "")
    if(TARGET BlitHalSDL AND NOT EMSCRIPTEN)
        # Compiled into every game that links Blit3D, so that its window fits the 3D screen without --panel. It is not
        # in Blit3D itself: a game's own object wins over the SDL runtime's default, a second library may not.
        file(CONFIGURE OUTPUT blit3d_panel.cpp CONTENT
"#include \"@CMAKE_CURRENT_SOURCE_DIR@/../../32blit-sdl/Panel.hpp\"
blit::Size game_panel_size() { return {@blit3d_screen_width@, @blit3d_screen_height@}; }
" @ONLY)
        target_sources(Blit3D INTERFACE
            "$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:${CMAKE_CURRENT_BINARY_DIR}/blit3d_panel.cpp>")
    endif()
endif()

option(BLIT3D_TESTS "Build the Blit3D public API and real SDK Surface tests" OFF)
option(BLIT3D_BUILD_EXAMPLE "Build the Blit3D SDK example" OFF)
if(BLIT3D_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
if(BLIT3D_BUILD_EXAMPLE)
    add_subdirectory(example)
endif()
