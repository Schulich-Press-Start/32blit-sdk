cmake_minimum_required(VERSION 3.21)
project(amberwell_courtyard LANGUAGES C CXX)

# Draw with two threads where the system has them. Four bands cost less than the default eight.
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Generic" AND NOT EMSCRIPTEN)
    set(BLIT3D_RENDER_THREADS 2 CACHE STRING "Blit3D native rendering threads (1 or 2)")
endif()
set(BLIT3D_BANDS 4 CACHE STRING "Blit3D rendering bands")

find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene
    HINTS ENV 32BLIT_DIR
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../32blit-sdk"
          "${CMAKE_CURRENT_SOURCE_DIR}/../.."
          "${CMAKE_CURRENT_SOURCE_DIR}/../../32blit-sdk")

blit_scene_game(game THREE_D PRECOMPILED_HEADERS SOURCES game.cpp)

# Use the actual SDK registrars, not a second handwritten native registration.
# The committed catalogue enables editor authoring before the first native build.
if(NOT CMAKE_CROSSCOMPILING)
    blit_component_metadata(game_registry "${CMAKE_CURRENT_SOURCE_DIR}/registry.json"
        "${32BLIT_DIR}/libs/world/three_d_components.cpp"
        "${32BLIT_DIR}/libs/world/physics_3d_components.cpp")
    add_dependencies(game game_registry)
    add_dependencies(game_scene_data game_registry)
endif()
