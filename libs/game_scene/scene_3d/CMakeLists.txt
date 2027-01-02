# The 3D scene libraries of a game. A directory of their own, so that they can be optimized in Debug builds without
# changing the flags of the game that uses them. Added by blit_scene_3d_targets().
include("${CMAKE_CURRENT_LIST_DIR}/../../world/OptimizedDebug.cmake")
blit_optimize_debug_libraries()
blit_scene_3d_library(BlitScene3D Blit3D)
if(TARGET BlitGameScene)
    add_library(BlitGameScene3D STATIC ../scene_3d_game.cpp)
    target_compile_features(BlitGameScene3D PUBLIC cxx_std_17)
    target_include_directories(BlitGameScene3D PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
    target_link_libraries(BlitGameScene3D PUBLIC BlitScene3D BlitGameScene)
endif()
