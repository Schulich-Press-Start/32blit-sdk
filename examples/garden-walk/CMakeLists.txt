cmake_minimum_required(VERSION 3.21)
project(garden_walk LANGUAGES C CXX)

find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene
    HINTS ENV 32BLIT_DIR
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../32blit-sdk"
          "${CMAKE_CURRENT_SOURCE_DIR}/../.."
          "${CMAKE_CURRENT_SOURCE_DIR}/../../32blit-sdk")
blit_scene_game(game PRECOMPILED_HEADERS SOURCES game.cpp)

if(NOT CMAKE_CROSSCOMPILING)
    blit_component_metadata(garden_registry registry.json)
    add_dependencies(game garden_registry)
endif()
