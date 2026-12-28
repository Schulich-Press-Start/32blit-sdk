cmake_minimum_required(VERSION 3.21)
project(first_game LANGUAGES C CXX)

find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene
    HINTS ENV 32BLIT_DIR
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../32blit-sdk"
          "${CMAKE_CURRENT_SOURCE_DIR}/../.."
          "${CMAKE_CURRENT_SOURCE_DIR}/../../32blit-sdk")
blit_scene_game(game SOURCES game.cpp)

if(NOT CMAKE_CROSSCOMPILING)
    blit_component_metadata(first_game_registry registry.json)
    add_dependencies(game first_game_registry)
endif()
