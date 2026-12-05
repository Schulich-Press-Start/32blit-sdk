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
