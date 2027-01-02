cmake_minimum_required(VERSION 3.21)
project(blit_scene_3d_tests LANGUAGES C CXX)
enable_testing()
# Configured on its own, supply only the package prerequisites, as tools/three-d-checks does.
# The full package would add the SDL HAL, which BlitGameScene then links, and these tests
# supply their own engine API instead of a display or device HAL.
if(PROJECT_IS_TOP_LEVEL)
    get_filename_component(blit_scene_tests_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
    set(CMAKE_CXX_STANDARD 17)
    set(CMAKE_CXX_STANDARD_REQUIRED ON)
    set(CMAKE_CXX_EXTENSIONS OFF)
    add_subdirectory("${blit_scene_tests_sdk}/3rd-party" sdk-third-party)
    add_subdirectory("${blit_scene_tests_sdk}/32blit" sdk-engine)
    add_subdirectory("${blit_scene_tests_sdk}/libs/world" sdk-world EXCLUDE_FROM_ALL)
    set(BLIT_ONCE TRUE)
endif()
find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene ThreeD
    HINTS ENV 32BLIT_DIR PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
include("${CMAKE_CURRENT_SOURCE_DIR}/../Scene3D.cmake")
if(NOT TARGET BlitGameScene)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/.." "${CMAKE_CURRENT_BINARY_DIR}/scene-runtime")
endif()
blit_scene_3d_targets()
include("${CMAKE_CURRENT_SOURCE_DIR}/../ModelImport.cmake")
blit_model_import_target()
include("${CMAKE_CURRENT_SOURCE_DIR}/../UiScreen.cmake")
blit_ui_screen_target()

set(components "${CMAKE_CURRENT_SOURCE_DIR}/../../world/three_d_components.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../world/physics_3d_components.cpp")
set(surface_api "${CMAKE_CURRENT_SOURCE_DIR}/../../three_d/tests/surface_api.cpp")
add_executable(scene_3d_assets_test scene_3d_assets_test.cpp ${components} "${surface_api}")
target_link_libraries(scene_3d_assets_test PRIVATE BlitProjectAssets)
add_executable(scene_3d_test scene_3d_test.cpp ${components} "${surface_api}")
target_link_libraries(scene_3d_test PRIVATE BlitScene3D)
add_executable(ui_screen_test ui_screen_test.cpp "${surface_api}")
target_link_libraries(ui_screen_test PRIVATE BlitUiScreen)
add_executable(screen_ui_test screen_ui_test.cpp ${components} "${surface_api}")
target_link_libraries(screen_ui_test PRIVATE BlitScene3D)
add_executable(output_scale_test output_scale_test.cpp ${components} "${surface_api}")
target_link_libraries(output_scale_test PRIVATE BlitScene3D)
foreach(target IN ITEMS scene_3d_assets_test scene_3d_test ui_screen_test screen_ui_test output_scale_test)
    set_target_properties(${target} PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
endforeach()
# Renders a project's scene to an image; the light-baking test compares runtime and baked frames.
add_executable(scene_3d_capture scene_3d_capture.cpp ${components} "${surface_api}")
target_link_libraries(scene_3d_capture PRIVATE BlitScene3D)
set_target_properties(scene_3d_capture PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_Interpreter_FOUND)
    execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import numpy, PIL, zstandard, defusedxml"
        RESULT_VARIABLE blit_bake_modules OUTPUT_QUIET ERROR_QUIET)
    if(blit_bake_modules EQUAL 0)
        add_test(NAME Scene3D.LightBake COMMAND "${CMAKE_COMMAND}" -E env
            "BLIT_SCENE_CAPTURE=$<TARGET_FILE:scene_3d_capture>"
            "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/blit-tools/tests/test_light_bake.py")
        set_tests_properties(Scene3D.LightBake PROPERTIES TIMEOUT 120)
        add_test(NAME Tools.BlitDev COMMAND "${Python3_EXECUTABLE}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../../../tools/blit-tools/tests/test_blit_dev.py")
        set_tests_properties(Tools.BlitDev PROPERTIES TIMEOUT 30)
    endif()
endif()
# The isolated 320x240 pass cost is measured on hardware, not asserted in CTest.
add_executable(post_fx_3d_bench EXCLUDE_FROM_ALL post_fx_3d_bench.cpp "${surface_api}")
target_link_libraries(post_fx_3d_bench PRIVATE BlitScene3D BlitEngine)
set_target_properties(post_fx_3d_bench PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)

add_executable(day_cycle_3d_test day_cycle_3d_test.cpp ../day_cycle_3d.cpp)
target_link_libraries(day_cycle_3d_test PRIVATE Blit3D)
target_include_directories(day_cycle_3d_test PRIVATE ..)
set_target_properties(day_cycle_3d_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Scene3D.DayCycle COMMAND day_cycle_3d_test)
# Atmosphere kernel cost at 320x240, for the handheld; no pass or fail.
add_executable(effects_bench EXCLUDE_FROM_ALL ../../../tools/three-d-checks/effects_bench.cpp ../day_cycle_3d.cpp)
target_link_libraries(effects_bench PRIVATE Blit3D)
target_include_directories(effects_bench PRIVATE ..)
set_target_properties(effects_bench PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
# A screen full of each kind of sky through the renderer, with this build's lanes; no pass or fail.
add_executable(blit_sky_bench EXCLUDE_FROM_ALL ../../../tools/three-d-checks/sky_bench.cpp ../day_cycle_3d.cpp "${surface_api}")
target_link_libraries(blit_sky_bench PRIVATE Blit3D BlitEngine)
target_include_directories(blit_sky_bench PRIVATE ..)
target_compile_definitions(blit_sky_bench PRIVATE BLIT3D_RENDER_THREADS=${BLIT3D_RENDER_THREADS})
set_target_properties(blit_sky_bench PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_executable(post_fx_3d_test post_fx_3d_test.cpp "${surface_api}")
target_link_libraries(post_fx_3d_test PRIVATE BlitScene3D BlitEngine)
target_compile_definitions(post_fx_3d_test PRIVATE BLIT3D_TEST_LANES=${BLIT3D_RENDER_THREADS})
set_target_properties(post_fx_3d_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME Scene3D.PostFx COMMAND post_fx_3d_test)
set_tests_properties(Scene3D.PostFx PROPERTIES TIMEOUT 60)

add_test(NAME Scene3D.Assets COMMAND scene_3d_assets_test)
add_test(NAME Scene3D.Runtime COMMAND scene_3d_test)
add_test(NAME Scene3D.OutputScale COMMAND output_scale_test)
add_test(NAME UiScreen.Behavior COMMAND ui_screen_test)
add_test(NAME ScreenUi.Over3D COMMAND screen_ui_test)
set_tests_properties(Scene3D.Assets Scene3D.Runtime Scene3D.OutputScale UiScreen.Behavior ScreenUi.Over3D PROPERTIES TIMEOUT 120)

include(FetchContent)
FetchContent_Declare(googletest
    URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
    URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c)
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)
add_executable(model_import_test model_import_test.cpp ${components} "${surface_api}")
target_link_libraries(model_import_test PRIVATE BlitModelImport GTest::gtest_main)
set_target_properties(model_import_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
include(GoogleTest)
gtest_discover_tests(model_import_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(project_path_test project_path_test.cpp "${surface_api}")
target_link_libraries(project_path_test PRIVATE BlitProjectAssets GTest::gtest_main)
set_target_properties(project_path_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(project_path_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

# Fixed-step hooks and render cadence use the actual engine without a display HAL.
add_executable(update_hooks_test ../../../32blit/engine/update_hooks_test.cpp "${surface_api}")
target_link_libraries(update_hooks_test PRIVATE BlitEngine GTest::gtest_main)
set_target_properties(update_hooks_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(update_hooks_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(render_timing_test ../../../32blit/engine/render_timing_test.cpp)
target_link_libraries(render_timing_test PRIVATE BlitEngine GTest::gtest_main)
set_target_properties(render_timing_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(render_timing_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(motion_interpolation_test motion_interpolation_test.cpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../../world/three_d_components.cpp")
target_link_libraries(motion_interpolation_test PRIVATE BlitWorld)
set_target_properties(motion_interpolation_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME GameScene.MotionPoses COMMAND motion_interpolation_test)

add_executable(game_scene_motion_test game_scene_motion_test.cpp ${components})
target_link_libraries(game_scene_motion_test PRIVATE BlitGameScene3D)
set_target_properties(game_scene_motion_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME GameScene.MotionRuntime COMMAND game_scene_motion_test)
set_tests_properties(GameScene.MotionPoses GameScene.MotionRuntime PROPERTIES TIMEOUT 30)

add_executable(mixed_scenes_test mixed_scenes_test.cpp ${components})
target_link_libraries(mixed_scenes_test PRIVATE BlitGameScene3D GTest::gtest_main)
set_target_properties(mixed_scenes_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(mixed_scenes_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

# The debug bridge needs desktop sockets and threads.
if(WIN32 OR (UNIX AND TARGET Threads::Threads))
    add_executable(bridge_hit_test bridge_hit_test.cpp ../scene_3d_game.cpp ../../bridge/bridge.cpp ${components})
    target_include_directories(bridge_hit_test PRIVATE ../../bridge)
    target_compile_definitions(bridge_hit_test PRIVATE BLIT_DEV_BRIDGE=1)
    target_link_libraries(bridge_hit_test PRIVATE BlitGameScene3D $<$<BOOL:${WIN32}>:ws2_32>)
    set_target_properties(bridge_hit_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
    add_test(NAME GameScene.BridgeHit COMMAND bridge_hit_test)
    set_tests_properties(GameScene.BridgeHit PROPERTIES TIMEOUT 60)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/ParticleTests.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/ModuleTests.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/ReprojectionTests.cmake")

add_executable(native_assets_test native_assets_test.cpp)
target_link_libraries(native_assets_test PRIVATE BlitGameScene)
set_target_properties(native_assets_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
target_compile_definitions(native_assets_test PRIVATE NATIVE_ASSET_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures/tiled12")
add_test(NAME GameScene.NativeAssets COMMAND native_assets_test)
set_tests_properties(GameScene.NativeAssets PROPERTIES TIMEOUT 20)

add_test(NAME GameScene.GeneratedData COMMAND "${CMAKE_COMMAND}"
    "-DSOURCE_FIXTURE=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/tiled12/payload"
    "-DCONSUMER=$<TARGET_FILE:native_assets_test>" "-DBINARY_ROOT=${CMAKE_CURRENT_BINARY_DIR}"
    "-DSCENE_SDK=${CMAKE_CURRENT_SOURCE_DIR}/.." -P "${CMAKE_CURRENT_SOURCE_DIR}/stage_scene_test.cmake")
set_tests_properties(GameScene.GeneratedData PROPERTIES TIMEOUT 20)
add_test(NAME GameScene.ProjectScene3D COMMAND "${CMAKE_COMMAND}"
    "-DSCENE_3D_TEST_ROOT=${CMAKE_CURRENT_BINARY_DIR}/project-scene-3d" -P "${CMAKE_CURRENT_SOURCE_DIR}/project_scene_3d_test.cmake")
set_tests_properties(GameScene.ProjectScene3D PROPERTIES RUN_SERIAL TRUE TIMEOUT 20)
add_test(NAME GameScene.OptimizedDebug COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/../../world/tests/optimized_debug_test.cmake")

# Exercise the native PCM path independently of a display or device HAL.
add_executable(native_audio_cues_test native_audio_cues_test.cpp ../audio_cues.cpp)
target_link_libraries(native_audio_cues_test PRIVATE BlitGameScene)
set_target_properties(native_audio_cues_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
add_test(NAME GameScene.NativeAudioCues COMMAND native_audio_cues_test)
set_tests_properties(GameScene.NativeAudioCues PROPERTIES TIMEOUT 20)

# D-pad helpers and PhaseTimer, against the real engine input state.
add_executable(engine_gameplay_helpers_test ../../../32blit/engine/input_test.cpp
    ../../../32blit/engine/phase_timer_test.cpp "${surface_api}")
target_link_libraries(engine_gameplay_helpers_test PRIVATE BlitEngine GTest::gtest_main)
set_target_properties(engine_gameplay_helpers_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(engine_gameplay_helpers_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

# GridWalker, camera centring and hidden sprites over real project files.
add_executable(game_scene_gameplay_test game_scene_gameplay_test.cpp)
target_link_libraries(game_scene_gameplay_test PRIVATE BlitGameScene GTest::gtest_main)
set_target_properties(game_scene_gameplay_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
gtest_discover_tests(game_scene_gameplay_test DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)
