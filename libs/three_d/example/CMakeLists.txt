cmake_minimum_required(VERSION 3.21)
project(blit_three_d_example LANGUAGES C CXX)

if(NOT TARGET Blit3D)
    find_package(32BLIT CONFIG REQUIRED COMPONENTS ThreeD
        HINTS ENV 32BLIT_DIR PATHS "${CMAKE_CURRENT_SOURCE_DIR}/../../..")
endif()
blit_executable(blit_three_d_example game.cpp)
target_link_libraries(blit_three_d_example Blit3D)
set_target_properties(blit_three_d_example PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
