cmake_minimum_required(VERSION 3.21)
project(blit_three_d_checks LANGUAGES C CXX)

get_filename_component(blit_checks_sdk "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(32BLIT_DIR "${blit_checks_sdk}" CACHE PATH "SDK under test")
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BLIT3D_CHECKS_SANITIZERS "Instrument headless checks with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(BLIT3D_CHECKS_SANITIZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$" OR
       CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        message(FATAL_ERROR "BLIT3D_CHECKS_SANITIZERS requires a GCC-compatible AddressSanitizer/UndefinedBehaviorSanitizer compiler")
    endif()
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=all)
    add_link_options(-fsanitize=address,undefined)
endif()

# Supply only the package prerequisites: bypass platform, display and packer setup.
add_subdirectory("${32BLIT_DIR}/3rd-party" sdk-third-party)
add_subdirectory("${32BLIT_DIR}/32blit" sdk-engine)
add_subdirectory("${32BLIT_DIR}/libs/world" sdk-world EXCLUDE_FROM_ALL)
set(BLIT_ONCE TRUE)
find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene ThreeD
    PATHS "${32BLIT_DIR}" NO_DEFAULT_PATH)
# Created before the renderer tests so the benchmark's --mesh fixture can load a
# real .mesh.json through the same loader a running scene uses.
include("${32BLIT_DIR}/libs/game_scene/ProjectAssets.cmake")
blit_project_assets_target()
enable_testing()
if(NOT TARGET blit_three_d_tests)
    add_subdirectory("${32BLIT_DIR}/libs/three_d/tests" renderer-tests)
endif()
add_subdirectory("${32BLIT_DIR}/libs/game_scene/tests" scene-tests)

# Port timing and panel checks need neither a display HAL nor libdrm.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_subdirectory("${32BLIT_DIR}/32blit-linux/tests" native-tests)
endif()
