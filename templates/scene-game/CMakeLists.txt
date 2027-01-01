cmake_minimum_required(VERSION 3.21)
project(scene_game LANGUAGES C CXX)

option(BLIT_SCENE_3D "Enable registered 3D scenes in this game" OFF)
find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene
    HINTS ENV 32BLIT_DIR
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../32blit-sdk" "${CMAKE_CURRENT_SOURCE_DIR}/../..")

if(BLIT_SCENE_3D)
    blit_scene_game(game THREE_D PRECOMPILED_HEADERS SOURCES game.cpp)
else()
    blit_scene_game(game PRECOMPILED_HEADERS SOURCES game.cpp)
endif()

# Export the registry from this SDK build, not a stale packaged preview runtime.
# Custom component registration sources belong in both game SOURCES and this list.
if(NOT CMAKE_CROSSCOMPILING)
    set(registry_sources)
    if(BLIT_SCENE_3D)
        list(APPEND registry_sources "${32BLIT_DIR}/libs/world/three_d_components.cpp"
            "${32BLIT_DIR}/libs/world/physics_3d_components.cpp")
    endif()
    blit_component_metadata(scene_game_registry "${CMAKE_CURRENT_BINARY_DIR}/registry.json" ${registry_sources})
    add_dependencies(game scene_game_registry)
endif()
