cmake_minimum_required(VERSION 3.21)
project(three_d_physics_workshop LANGUAGES C CXX)

find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene
    HINTS ENV 32BLIT_DIR
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../32blit-sdk"
          "${CMAKE_CURRENT_SOURCE_DIR}/../.."
          "${CMAKE_CURRENT_SOURCE_DIR}/../../32blit-sdk")

blit_scene_game(game THREE_D SOURCES game.cpp)

# Use the actual SDK registrars, not a second handwritten native registration.
# The committed catalogue enables editor authoring before the first native build.
if(NOT CMAKE_CROSSCOMPILING)
    blit_component_metadata(game_registry "${CMAKE_CURRENT_SOURCE_DIR}/registry.json"
        "${32BLIT_DIR}/libs/world/three_d_components.cpp"
        "${32BLIT_DIR}/libs/world/physics_3d_components.cpp")
    add_dependencies(game game_registry)
    add_dependencies(game_scene_data game_registry)
endif()
