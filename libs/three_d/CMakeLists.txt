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
set(BLIT3D_WIDTH 160 CACHE STRING "Blit3D compiled render width (160, 320, 480 or 640)")
set(BLIT3D_HEIGHT 120 CACHE STRING "Blit3D compiled render height (120, 240, 272 or 480)")
set(BLIT3D_BANDS 8 CACHE STRING "Blit3D rendering bands (1..32, dividing height, band height >=9)")
set(BLIT3D_RENDER_THREADS 1 CACHE STRING "Blit3D native rendering threads (1 or 2)")
set(BLIT3D_RENDER_WORKER_CPU -1 CACHE STRING "Linux worker CPU index; -1 inherits scheduler placement")
option(BLIT3D_CPU_PROFILE "Build opt-in native Linux CPU-stage diagnostics" OFF)
option(BLIT3D_RASTER_PROFILE "Build opt-in raster work counters, not performance timings" OFF)
if(BLIT3D_CPU_PROFILE AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
    message(FATAL_ERROR "BLIT3D_CPU_PROFILE requires native Linux CPU clocks")
endif()
set_property(CACHE BLIT3D_WIDTH PROPERTY STRINGS 160 320 480 640)
set_property(CACHE BLIT3D_HEIGHT PROPERTY STRINGS 120 240 272 480)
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
if(NOT ((BLIT3D_WIDTH STREQUAL "160" AND BLIT3D_HEIGHT STREQUAL "120") OR
        (BLIT3D_WIDTH STREQUAL "320" AND BLIT3D_HEIGHT STREQUAL "240") OR
        (BLIT3D_WIDTH STREQUAL "480" AND BLIT3D_HEIGHT STREQUAL "272") OR
        (BLIT3D_WIDTH STREQUAL "640" AND BLIT3D_HEIGHT STREQUAL "480")))
    message(FATAL_ERROR "BLIT3D_WIDTH/BLIT3D_HEIGHT must be 160/120, 320/240, 480/272 or 640/480")
endif()
if(NOT BLIT3D_BANDS MATCHES "^[1-9][0-9]?$" OR BLIT3D_BANDS GREATER 32)
    message(FATAL_ERROR "BLIT3D_BANDS must be an integer from 1 through 32")
endif()
math(EXPR blit3d_band_remainder "${BLIT3D_HEIGHT} % ${BLIT3D_BANDS}")
math(EXPR blit3d_band_height "${BLIT3D_HEIGHT} / ${BLIT3D_BANDS}")
if(NOT blit3d_band_remainder EQUAL 0 OR blit3d_band_height LESS 9)
    # Upstream's exposure sampling reaches floor(3*band_height/4)+2;
    # smaller bands are unsafe. Do not silently change its shader algorithms.
    message(FATAL_ERROR "BLIT3D_BANDS must divide BLIT3D_HEIGHT exactly and leave at least 9 rows per band")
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

# The source list is the proven single-threaded evaluation's actual Pip3D list.
# Neither upstream component registration nor asset prebuilds are invoked.
add_library(Blit3DPip3D STATIC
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
    "${blit3d_patched_include}/Rendering/Renderer.cpp")
add_library(Blit3D STATIC three_d.cpp physics_3d.cpp)
target_compile_features(Blit3D PUBLIC cxx_std_17)
target_include_directories(Blit3D PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(Blit3D PRIVATE BlitEngine Blit3DPip3D)
target_compile_definitions(Blit3D PRIVATE BLIT3D_RENDER_WORKER_CPU=${BLIT3D_RENDER_WORKER_CPU})
target_compile_definitions(Blit3D PRIVATE BLIT3D_CPU_PROFILE=$<BOOL:${BLIT3D_CPU_PROFILE}>)
if(BLIT3D_RENDER_THREADS STREQUAL "2")
    find_package(Threads REQUIRED)
    target_link_libraries(Blit3DPip3D PRIVATE Threads::Threads)
    target_link_libraries(Blit3D PRIVATE Threads::Threads)
endif()

# All vendor headers/macros, private shader/projection adaptations, portability
# forced include and C++20 remain private. Blit3D consumers require only C++17.
foreach(target IN ITEMS Blit3DPip3D Blit3D)
    target_compile_features(${target} PRIVATE cxx_std_20)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 20 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    target_include_directories(${target} PRIVATE
        "${blit3d_patched_include}" "${blit3d_pip_root}" "${blit3d_pipcore_include}")
    target_compile_definitions(${target} PRIVATE
        BLIT3D_WIDTH=${BLIT3D_WIDTH} BLIT3D_HEIGHT=${BLIT3D_HEIGHT} BLIT3D_BANDS=${BLIT3D_BANDS}
        BLIT3D_RENDER_THREADS=${BLIT3D_RENDER_THREADS}
        BLIT3D_RASTER_PROFILE=$<BOOL:${BLIT3D_RASTER_PROFILE}>
        PIP3D_SCREEN_WIDTH=${BLIT3D_WIDTH} PIP3D_SCREEN_HEIGHT=${BLIT3D_HEIGHT}
        PIP3D_SCREEN_BAND_COUNT=${BLIT3D_BANDS}
        PIP3D_SIMD=0 PIP3D_TILED_RENDERING=0 PIP3D_ENABLE_LOGGING=0
        PIP3D_ENABLE_GIZMOS=0 PIP3D_ENABLE_DRAW_TELEMETRY=1 PIP3D_DEBUG_DRAW=1)
    if(blit3d_msvc)
        set_target_properties(${target} PROPERTIES MSVC_RUNTIME_CHECKS "")
        target_compile_options(${target} PRIVATE /O2 "/FI${CMAKE_CURRENT_SOURCE_DIR}/compiler_port.hpp")
    else()
        target_compile_options(${target} PRIVATE -O3 -fno-math-errno -fno-trapping-math
            -include "${CMAKE_CURRENT_SOURCE_DIR}/compiler_port.hpp")
    endif()
endforeach()

option(BLIT3D_TESTS "Build the Blit3D public API and real SDK Surface tests" OFF)
option(BLIT3D_BUILD_EXAMPLE "Build the Blit3D SDK example" OFF)
if(BLIT3D_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
if(BLIT3D_BUILD_EXAMPLE)
    add_subdirectory(example)
endif()
