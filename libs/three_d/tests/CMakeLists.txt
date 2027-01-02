cmake_minimum_required(VERSION 3.21)
project(blit_three_d_tests LANGUAGES C CXX)

enable_testing()
if(NOT TARGET Blit3D)
    find_package(32BLIT CONFIG REQUIRED COMPONENTS ThreeD
        HINTS ENV 32BLIT_DIR PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
endif()

# Link the real SDK Surface, blending and file implementation, but no display HAL.
add_executable(blit_three_d_tests three_d_test.cpp surface_api.cpp)
target_link_libraries(blit_three_d_tests PRIVATE Blit3D BlitEngine)
set_target_properties(blit_three_d_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.PublicAPI COMMAND blit_three_d_tests)
set_tests_properties(Blit3D.PublicAPI PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)

add_executable(blit_render_modes_tests render_modes_test.cpp surface_api.cpp)
target_link_libraries(blit_render_modes_tests PRIVATE Blit3D BlitEngine)
set_target_properties(blit_render_modes_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.RenderModes COMMAND blit_render_modes_tests)
set_tests_properties(Blit3D.RenderModes PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)

# A game that links Blit3D but not the scene layer opens at the size of its 3D screen, and never below 320x240.
if(COMMAND blit_panel_test)
    math(EXPR panel_width "${BLIT3D_WIDTH} * ${BLIT3D_OUTPUT_SCALE}")
    math(EXPR panel_height "${BLIT3D_HEIGHT} * ${BLIT3D_OUTPUT_SCALE}")
    if(panel_width LESS 320)
        set(panel_width 320)
        set(panel_height 240)
    endif()
    blit_executable(blit_panel_game_3d ../../../32blit-sdl/tests/panel_game.cpp)
    target_link_libraries(blit_panel_game_3d Blit3D)
    blit_panel_test(Blit3D.DefaultPanel blit_panel_game_3d ${panel_width}x${panel_height})
    blit_panel_test(Blit3D.ChosenPanel blit_panel_game_3d 400x300 --panel 400x300)
endif()

add_executable(blit_band_reuse_tests band_reuse_test.cpp surface_api.cpp)
target_link_libraries(blit_band_reuse_tests PRIVATE Blit3D BlitEngine)
set_target_properties(blit_band_reuse_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_compile_definitions(blit_band_reuse_tests PRIVATE BLIT3D_TEST_BANDS=${BLIT3D_BANDS})
add_test(NAME Blit3D.BandReuse COMMAND blit_band_reuse_tests)
set_tests_properties(Blit3D.BandReuse PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)

add_executable(blit_flat_camera_tests flat_camera_test.cpp surface_api.cpp)
target_link_libraries(blit_flat_camera_tests PRIVATE Blit3D BlitEngine)
set_target_properties(blit_flat_camera_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.FlatCamera COMMAND blit_flat_camera_tests)
set_tests_properties(Blit3D.FlatCamera PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)

# Counts every allocation, so it stays a program of its own.
add_executable(blit_held_in_front_tests held_in_front_test.cpp surface_api.cpp)
target_link_libraries(blit_held_in_front_tests PRIVATE Blit3D BlitEngine)
set_target_properties(blit_held_in_front_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.HeldInFront COMMAND blit_held_in_front_tests)
set_tests_properties(Blit3D.HeldInFront PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)

# Water in finished frames, against a mesh and against one band as high as the frame.
add_executable(blit_water_render_tests water_render_test.cpp surface_api.cpp)
target_link_libraries(blit_water_render_tests PRIVATE Blit3D BlitEngine)
set_target_properties(blit_water_render_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
# It repeats the renderer's own float setup, which must round the same way.
if(NOT MSVC)
    target_compile_options(blit_water_render_tests PRIVATE "-ffp-contract=${BLIT3D_FP_CONTRACT}")
endif()
add_test(NAME Blit3D.Water COMMAND blit_water_render_tests)
set_tests_properties(Blit3D.Water PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)

# tools/three-d-checks adds this directory through find_package, as a sibling of
# libs/three_d, so the parent scope's guard-banded sizes are not visible there.
# Recompute them from the cached screen options, which are the renderer's source.
if(NOT DEFINED blit3d_render_width)
    math(EXPR blit3d_render_width "${BLIT3D_WIDTH} + 2 * ${BLIT3D_GUARD_BAND}")
    math(EXPR blit3d_render_height "${BLIT3D_HEIGHT} + 3 * ${BLIT3D_GUARD_BAND} / 2")
endif()

# --mesh measures imported models through the SDK's own asset loader instead of
# generated cubes. That loader sits on the world and project-asset targets, so the
# mode exists only in builds that provide them (tools/three-d-checks does, and that
# is where the capacity gates run). A bare BLIT3D_TESTS build of libs/three_d keeps
# the lean procedural fixture and nothing else.
set(blit3d_bench_mesh OFF)
if(TARGET BlitProjectAssets)
    set(blit3d_bench_mesh ON)
endif()

# Provenance for captured checksums: report the policy actually compiled in.
if(MSVC)
    set(blit3d_bench_fp_contract "msvc-fp-precise")
else()
    set(blit3d_bench_fp_contract "${BLIT3D_FP_CONTRACT}")
endif()

# Public C++17 consumer of the real renderer and Surface, without a display HAL.
# Kept out of both the default build and CTest: timings have no pass/fail budget.
add_executable(blit_renderer_bench EXCLUDE_FROM_ALL renderer_bench.cpp surface_api.cpp)
target_link_libraries(blit_renderer_bench PRIVATE Blit3D BlitEngine)
set_target_properties(blit_renderer_bench PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
if(blit3d_bench_mesh)
    target_link_libraries(blit_renderer_bench PRIVATE BlitProjectAssets)
endif()
# libs/three_d computes the render size in its own directory scope, which a build that adds this
# directory itself (tools/three-d-checks) does not inherit, so derive it from the cache settings.
math(EXPR blit3d_bench_width "${BLIT3D_WIDTH} + 2 * ${BLIT3D_GUARD_BAND}")
math(EXPR blit3d_bench_height "${BLIT3D_HEIGHT} + 3 * ${BLIT3D_GUARD_BAND} / 2")
target_compile_definitions(blit_renderer_bench PRIVATE
    BLIT3D_BENCH_MESH=$<BOOL:${blit3d_bench_mesh}>
    BLIT3D_BENCH_WIDTH=${blit3d_bench_width} BLIT3D_BENCH_HEIGHT=${blit3d_bench_height}
    BLIT3D_BENCH_BANDS=${BLIT3D_BANDS} BLIT3D_BENCH_LANES=${BLIT3D_RENDER_THREADS}
    BLIT3D_BENCH_WORKER_CPU=${BLIT3D_RENDER_WORKER_CPU}
    BLIT3D_BENCH_COMPILER_ID="${CMAKE_CXX_COMPILER_ID}"
    BLIT3D_BENCH_COMPILER_VERSION="${CMAKE_CXX_COMPILER_VERSION}"
    BLIT3D_BENCH_FP_CONTRACT="${blit3d_bench_fp_contract}"
    BLIT3D_BENCH_BUILD_CONFIG="$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,unspecified>")

# Prices the CPU side of a skinned character: the 2-bone blend and the dynamic-mesh write,
# measured apart and together. Timings have no pass/fail budget, so this stays out of the
# default build and out of CTest; tools/three-d-checks records quote its columns.
add_executable(blit_skin_bench EXCLUDE_FROM_ALL skin_bench.cpp surface_api.cpp)
target_link_libraries(blit_skin_bench PRIVATE Blit3D BlitEngine)
set_target_properties(blit_skin_bench PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_compile_definitions(blit_skin_bench PRIVATE
    BLIT3D_BENCH_WIDTH=${blit3d_render_width} BLIT3D_BENCH_HEIGHT=${blit3d_render_height}
    BLIT3D_BENCH_BANDS=${BLIT3D_BANDS}
    BLIT3D_BENCH_COMPILER_ID="${CMAKE_CXX_COMPILER_ID}"
    BLIT3D_BENCH_COMPILER_VERSION="${CMAKE_CXX_COMPILER_VERSION}"
    BLIT3D_BENCH_BUILD_CONFIG="$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,unspecified>")

# The particle simulation and how it is drawn. Counts every allocation, so it stays a program of its own.
add_executable(blit_particles_3d_tests particles_3d_test.cpp surface_api.cpp)
target_link_libraries(blit_particles_3d_tests PRIVATE Blit3D BlitEngine)
set_target_properties(blit_particles_3d_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.Particles COMMAND blit_particles_3d_tests)
set_tests_properties(Blit3D.Particles PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)
# The cost of every preset near and far, and the picture sheet; not a test.
add_executable(blit_particles_bench EXCLUDE_FROM_ALL particles_bench.cpp surface_api.cpp)
target_link_libraries(blit_particles_bench PRIVATE Blit3D BlitEngine)
set_target_properties(blit_particles_bench PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)

add_executable(blit_skeleton_3d_tests skeleton_3d_test.cpp)
target_link_libraries(blit_skeleton_3d_tests PRIVATE Blit3D)
set_target_properties(blit_skeleton_3d_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.SkeletonMaths COMMAND blit_skeleton_3d_tests)
set_tests_properties(Blit3D.SkeletonMaths PROPERTIES TIMEOUT 10)

# Counts every allocation, so it stays a program of its own. `--bench` prints the cost of a step.
add_executable(blit_ragdoll_3d_tests ragdoll_3d_test.cpp)
target_link_libraries(blit_ragdoll_3d_tests PRIVATE Blit3D)
set_target_properties(blit_ragdoll_3d_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.RagdollMaths COMMAND blit_ragdoll_3d_tests)
set_tests_properties(Blit3D.RagdollMaths PROPERTIES TIMEOUT 30)

add_executable(blit_pixel_art_sampling_tests pixel_art_sampling_test.cpp)
target_include_directories(blit_pixel_art_sampling_tests PRIVATE ..)
set_target_properties(blit_pixel_art_sampling_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.PixelArtSampling COMMAND blit_pixel_art_sampling_tests)

add_test(NAME Blit3D.RenderProfile COMMAND "${CMAKE_COMMAND}"
    "-DBLIT3D_PROFILE_TEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/render-profile-fixtures"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/render_profile_test.cmake")
set_tests_properties(Blit3D.RenderProfile PROPERTIES RUN_SERIAL TRUE TIMEOUT 30)

# Isolate global allocation replacements from the renderer/Surface tests.
add_executable(blit_physics_3d_tests physics_3d_test.cpp)
target_link_libraries(blit_physics_3d_tests PRIVATE Blit3D)
set_target_properties(blit_physics_3d_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.Physics COMMAND blit_physics_3d_tests)
set_tests_properties(Blit3D.Physics PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)

# Span checks use independent pixel/depth references and need no display HAL.
add_executable(blit_textured_span_tests textured_span_test.cpp)
target_include_directories(blit_textured_span_tests PRIVATE ..)
set_target_properties(blit_textured_span_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.texturedSpan COMMAND blit_textured_span_tests)
add_executable(blit_textured_span_bench EXCLUDE_FROM_ALL textured_span_bench.cpp)
target_include_directories(blit_textured_span_bench PRIVATE ..)
set_target_properties(blit_textured_span_bench PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)

# The 2x enlargement: exact doubling, edge smoothing, and NEON against scalar.
add_executable(blit_upscale_3d_tests upscale_3d_test.cpp ../upscale_3d.cpp)
set_target_properties(blit_upscale_3d_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.Upscale COMMAND blit_upscale_3d_tests)
add_executable(blit_upscale_3d_bench EXCLUDE_FROM_ALL upscale_3d_bench.cpp)
set_target_properties(blit_upscale_3d_bench PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)

# Ground shadows against a double-precision reference, without the renderer.
add_executable(blit_ground_shadow_tests ground_shadow_test.cpp)
target_include_directories(blit_ground_shadow_tests PRIVATE ..)
set_target_properties(blit_ground_shadow_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.GroundShadow COMMAND blit_ground_shadow_tests)
set_tests_properties(Blit3D.GroundShadow PROPERTIES TIMEOUT 120)

# Round shadows against a double-precision reference, then on a floor, a step, a slope and a ledge.
add_executable(blit_round_shadow_tests round_shadow_test.cpp surface_api.cpp)
target_include_directories(blit_round_shadow_tests PRIVATE ..)
target_link_libraries(blit_round_shadow_tests PRIVATE Blit3D BlitEngine)
set_target_properties(blit_round_shadow_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.RoundShadow COMMAND blit_round_shadow_tests)
set_tests_properties(Blit3D.RoundShadow PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)

# The spot light pass against a double-precision cone, NEON against scalar code, and the renderer that uses it.
# --pictures PREFIX writes its scenes; --checksum prints numbers that must not change with lanes or bands.
add_executable(blit_spot_light_tests spot_light_test.cpp surface_api.cpp)
target_include_directories(blit_spot_light_tests PRIVATE ..)
target_link_libraries(blit_spot_light_tests PRIVATE Blit3D BlitEngine)
target_compile_definitions(blit_spot_light_tests PRIVATE
    BLIT3D_TEST_WIDTH=${blit3d_render_width} BLIT3D_TEST_HEIGHT=${blit3d_render_height})
set_target_properties(blit_spot_light_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
if(NOT MSVC)
    # The renderer's own policy: NEON and scalar code then round alike.
    target_compile_options(blit_spot_light_tests PRIVATE -ffp-contract=${BLIT3D_FP_CONTRACT})
endif()
add_test(NAME Blit3D.SpotLight COMMAND blit_spot_light_tests)
set_tests_properties(Blit3D.SpotLight PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)

# Checks the smaller texture copies and measures how much a moving camera makes textures crawl,
# against a reference that averages 64 samples per pixel. --pictures PREFIX writes the frames.
add_executable(blit_mipmap_tests mipmap_test.cpp surface_api.cpp)
target_include_directories(blit_mipmap_tests PRIVATE ..)
target_link_libraries(blit_mipmap_tests PRIVATE Blit3D BlitEngine)
set_target_properties(blit_mipmap_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.Mipmaps COMMAND blit_mipmap_tests)
set_tests_properties(Blit3D.Mipmaps PROPERTIES RUN_SERIAL TRUE TIMEOUT 60)

# Shiny metal against the exact mirror direction of every pixel. --pictures PREFIX writes the built-in
# looks; --checksum prints a number that builds with one and two render lanes must share.
add_executable(blit_reflection_tests reflection_test.cpp surface_api.cpp)
target_include_directories(blit_reflection_tests PRIVATE ..)
target_link_libraries(blit_reflection_tests PRIVATE Blit3D BlitEngine)
add_test(NAME Blit3D.Reflection COMMAND blit_reflection_tests)
set_tests_properties(Blit3D.Reflection PROPERTIES RUN_SERIAL TRUE TIMEOUT 120)
# The same mesh with its normal material and with reflections, small and large on the screen.
add_executable(blit_reflection_bench EXCLUDE_FROM_ALL reflection_bench.cpp surface_api.cpp)
target_link_libraries(blit_reflection_bench PRIVATE Blit3D BlitEngine)
set_target_properties(blit_reflection_tests blit_reflection_bench PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)

# Atmosphere kernels against their scalar definitions, without the renderer.
add_executable(blit_fog_effect_tests fog_effect_test.cpp)
add_test(NAME Blit3D.FogEffect COMMAND blit_fog_effect_tests)
add_executable(blit_sky_effect_tests sky_effect_test.cpp)
add_test(NAME Blit3D.SkyEffect COMMAND blit_sky_effect_tests)
add_executable(blit_weather_effect_tests weather_effect_test.cpp)
add_test(NAME Blit3D.WeatherEffect COMMAND blit_weather_effect_tests)
add_executable(blit_water_effect_tests water_effect_test.cpp)
add_test(NAME Blit3D.WaterEffect COMMAND blit_water_effect_tests)
add_executable(blit_light_beam_tests light_beam_test.cpp)
add_test(NAME Blit3D.LightBeam COMMAND blit_light_beam_tests)
foreach(effect IN ITEMS fog_effect sky_effect weather_effect water_effect light_beam)
    target_include_directories(blit_${effect}_tests PRIVATE ..)
    set_target_properties(blit_${effect}_tests PROPERTIES
        CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
endforeach()

add_executable(blit_mapped_span_tests mapped_span_test.cpp)
target_include_directories(blit_mapped_span_tests PRIVATE ..)
set_target_properties(blit_mapped_span_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.MappedSpan COMMAND blit_mapped_span_tests)

# Exercise staged shaders without exposing private C++20 to game consumers.
add_executable(blit_texture_mapping_tests texture_mapping_test.cpp)
set_target_properties(blit_texture_mapping_tests PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
foreach(property IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS)
    get_target_property(value Blit3DPip3D ${property})
    if(value)
        if(property STREQUAL "COMPILE_OPTIONS" AND
           (MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC"))
            list(REMOVE_ITEM value /O2)
        endif()
        set_property(TARGET blit_texture_mapping_tests PROPERTY ${property} "${value}")
    endif()
endforeach()
add_test(NAME Blit3D.TextureMapping COMMAND blit_texture_mapping_tests)
set_tests_properties(Blit3D.TextureMapping PROPERTIES TIMEOUT 30)

# Real private billboard rasterizer against a plain per-pixel loop, and the cost of both.
add_executable(blit_billboard_span_tests billboard_span_test.cpp)
add_executable(blit_billboard_bench EXCLUDE_FROM_ALL billboard_bench.cpp)
# The particle pixel loop uses the same private header.
add_executable(blit_particle_draw_tests particle_draw_test.cpp)
foreach(target IN ITEMS blit_billboard_span_tests blit_billboard_bench blit_particle_draw_tests)
    set_target_properties(${target} PROPERTIES
        CXX_STANDARD 20 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    foreach(property IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS)
        get_target_property(value Blit3DPip3D ${property})
        if(value)
            if(property STREQUAL "COMPILE_OPTIONS" AND
               (MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC"))
                list(REMOVE_ITEM value /O2)
            endif()
            set_property(TARGET ${target} PROPERTY ${property} "${value}")
        endif()
    endforeach()
endforeach()
add_test(NAME Blit3D.ParticlePixels COMMAND blit_particle_draw_tests)
add_test(NAME Blit3D.BillboardSpans COMMAND blit_billboard_span_tests)
set_tests_properties(Blit3D.BillboardSpans PROPERTIES TIMEOUT 60)

add_executable(blit_smooth_raster_tests smooth_raster_test.cpp)
set_target_properties(blit_smooth_raster_tests PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
foreach(property IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS)
    get_target_property(value Blit3DPip3D ${property})
    if(value)
        if(property STREQUAL "COMPILE_OPTIONS" AND
           (MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC"))
            list(REMOVE_ITEM value /O2)
        endif()
        set_property(TARGET blit_smooth_raster_tests PROPERTY ${property} "${value}")
    endif()
endforeach()
add_test(NAME Blit3D.SmoothRaster COMMAND blit_smooth_raster_tests)
set_tests_properties(Blit3D.SmoothRaster PROPERTIES TIMEOUT 10)

add_executable(blit_three_d_mesh_reject_bench EXCLUDE_FROM_ALL mesh_reject_bench.cpp)
set_target_properties(blit_three_d_mesh_reject_bench PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)

add_executable(blit_raster_math_tests raster_math_test.cpp)
target_include_directories(blit_raster_math_tests PRIVATE ..)
set_target_properties(blit_raster_math_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.RasterEdges COMMAND blit_raster_math_tests)
add_executable(blit_raster_math_bench EXCLUDE_FROM_ALL raster_math_bench.cpp)
target_include_directories(blit_raster_math_bench PRIVATE ..)
set_target_properties(blit_raster_math_bench PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)

find_package(Threads REQUIRED)
add_executable(blit_render_worker_tests render_worker_test.cpp)
target_include_directories(blit_render_worker_tests PRIVATE ..)
target_link_libraries(blit_render_worker_tests PRIVATE Threads::Threads)
set_target_properties(blit_render_worker_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.RenderWorker COMMAND blit_render_worker_tests)
set_tests_properties(Blit3D.RenderWorker PROPERTIES TIMEOUT 10)

add_executable(blit_raster_profile_tests raster_profile_test.cpp)
target_include_directories(blit_raster_profile_tests PRIVATE ..)
set_target_properties(blit_raster_profile_tests PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Blit3D.RasterProfile COMMAND blit_raster_profile_tests)

# Real private rasterizer versus exact saved pixel packets. Neither capture nor
# replay changes the production renderer or its public C++17 interface.
add_executable(blit_raster_setup_bench EXCLUDE_FROM_ALL
    raster_setup_bench.cpp raster_setup_capture.cpp)
set_target_properties(blit_raster_setup_bench PROPERTIES
    CXX_STANDARD 20 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
foreach(property IN ITEMS INCLUDE_DIRECTORIES COMPILE_DEFINITIONS COMPILE_OPTIONS)
    get_target_property(value Blit3DPip3D ${property})
    if(value)
        # Release already uses /O2. Do not mix it with the check driver's /RTC
        # in MSVC Debug; only Release timings are meaningful comparisons.
        if(property STREQUAL "COMPILE_OPTIONS" AND
           (MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC"))
            list(REMOVE_ITEM value /O2)
        endif()
        set_property(TARGET blit_raster_setup_bench PROPERTY ${property} "${value}")
    endif()
endforeach()
