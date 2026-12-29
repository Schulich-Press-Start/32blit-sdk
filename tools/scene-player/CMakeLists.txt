cmake_minimum_required(VERSION 3.21)
project(blit_scene_player LANGUAGES C CXX)

# This executable is explicitly a local editor-preview runtime. Ordinary game
# Release builds retain the SDK's bridge-off default.
option(BLIT_RELEASE_BRIDGE "Enable local Pause/Step controls in this preview runtime" ON)
find_package(32BLIT CONFIG REQUIRED COMPONENTS Scene ThreeD
    HINTS ENV 32BLIT_DIR PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../..")
set(scene_sdk "${CMAKE_CURRENT_SOURCE_DIR}/../../libs/game_scene")
if(NOT TARGET BlitGameScene)
    add_subdirectory("${scene_sdk}" "${CMAKE_BINARY_DIR}/libs/game_scene" EXCLUDE_FROM_ALL)
endif()
include("${scene_sdk}/Scene3D.cmake")
blit_executable(blit_scene_player "${CMAKE_CURRENT_SOURCE_DIR}/../../templates/scene-game/game.cpp")
target_sources(blit_scene_player PRIVATE metadata.cpp)
target_link_libraries(blit_scene_player BlitGameScene)
blit_enable_scene_3d(blit_scene_player)
set_target_properties(blit_scene_player PROPERTIES OUTPUT_NAME game)

if(NOT CMAKE_CROSSCOMPILING)
    blit_component_metadata(scene_player_registry "${CMAKE_CURRENT_BINARY_DIR}/registry.json"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../libs/world/three_d_components.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../libs/world/physics_3d_components.cpp")
    add_dependencies(blit_scene_player scene_player_registry)
    add_custom_command(TARGET blit_scene_player POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${CMAKE_CURRENT_BINARY_DIR}/registry.json" "$<TARGET_FILE_DIR:blit_scene_player>/registry.json"
        VERBATIM)
endif()
