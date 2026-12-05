cmake_minimum_required(VERSION 3.21)
project(scene_game LANGUAGES C CXX)

option(BLIT_SCENE_3D "Enable registered 3D scenes in this game" OFF)
find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene
    HINTS ENV 32BLIT_DIR
    PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../32blit-sdk" "${CMAKE_CURRENT_SOURCE_DIR}/../..")

if(BLIT_SCENE_3D)
    blit_scene_game(game THREE_D SOURCES game.cpp)
else()
    blit_scene_game(game SOURCES game.cpp)
endif()
