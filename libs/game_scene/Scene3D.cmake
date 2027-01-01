include("${CMAKE_CURRENT_LIST_DIR}/ProjectAssets.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/UiScreen.cmake")
include(CheckCXXSourceCompiles)
# Native threads are not enough: the MinGW win32 thread model has no std::mutex or std::thread, so
# check that the compiler's standard library provides them. Cached as BLIT_SCENE_STD_THREADS.
function(blit_scene_check_std_threads)
    if(DEFINED CACHE{BLIT_SCENE_STD_THREADS})
        return()
    endif()
    set(CMAKE_REQUIRED_LIBRARIES Threads::Threads)
    set(CMAKE_REQUIRED_FLAGS "${CMAKE_CXX17_STANDARD_COMPILE_OPTION}")
    check_cxx_source_compiles("
        #include <condition_variable>
        #include <mutex>
        #include <thread>
        int main() {
            std::mutex m;
            std::condition_variable cv;
            std::lock_guard<std::mutex> lock(m);
            std::thread t([] {});
            t.join();
            return 0;
        }" BLIT_SCENE_STD_THREADS)
    if(NOT BLIT_SCENE_STD_THREADS)
        message(WARNING "Scene3D: this toolchain has no std::mutex/std::thread (e.g. MinGW win32 thread model); "
            "building single-threaded, Reprojection3D stays Off. Use a posix thread model compiler to enable it.")
    endif()
endfunction()

# The scene layer over one Blit3D build; it inherits that build's render size and namespace.
function(blit_scene_3d_library target blit3d)
    add_library(${target} STATIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/scene_3d.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/post_fx_3d.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/screen_layers_3d.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/day_cycle_3d.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/spatial_audio_3d.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/reprojection_3d.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/reprojection_3d_environment.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/reproject_3d.cpp")
    target_compile_features(${target} PUBLIC cxx_std_17)
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    target_link_libraries(${target} PUBLIC BlitWorld BlitProjectAssets BlitUiScreen ${blit3d})
    target_compile_definitions(${target} PRIVATE BLIT3D_CPU_PROFILE=$<BOOL:${BLIT3D_CPU_PROFILE}>)
    # Reprojection renders on a second thread. Bare-metal and single-threaded web builds have
    # none, so there it compiles without one and stays Off.
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Generic" AND NOT EMSCRIPTEN)
        find_package(Threads)
    endif()
    if(Threads_FOUND)
        blit_scene_check_std_threads()
    endif()
    if(Threads_FOUND AND BLIT_SCENE_STD_THREADS)
        target_link_libraries(${target} PUBLIC Threads::Threads)
        target_compile_definitions(${target} PRIVATE BLIT_SCENE_THREADS=1)
    endif()
endfunction()

function(blit_scene_3d_targets)
    set(scene_sdk "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    if(NOT TARGET Blit3D)
        find_package(32BLIT CONFIG REQUIRED COMPONENTS ThreeD
            PATHS "${scene_sdk}/../.." NO_DEFAULT_PATH)
    endif()
    blit_project_assets_target()
    blit_ui_screen_target()
    if(NOT TARGET BlitScene3D)
        blit_scene_3d_library(BlitScene3D Blit3D)
    endif()
    if(TARGET BlitGameScene AND NOT TARGET BlitGameScene3D)
        add_library(BlitGameScene3D STATIC "${scene_sdk}/scene_3d_game.cpp")
        target_compile_features(BlitGameScene3D PUBLIC cxx_std_17)
        target_include_directories(BlitGameScene3D PUBLIC "${scene_sdk}")
        target_link_libraries(BlitGameScene3D PUBLIC BlitScene3D BlitGameScene)
    endif()
endfunction()

# For a build of Blit3D with BLIT3D_RENDER_VARIANTS (the editor): BlitScene3D_<size> over each
# Blit3D_<size>. Each carries its size's BLIT3D_VARIANT definition, so link it PRIVATE into code that
# is itself compiled once per size, and never into code shared between sizes.
function(blit_scene_3d_variant_targets)
    blit_project_assets_target()
    blit_ui_screen_target()
    foreach(size IN LISTS BLIT3D_RENDER_VARIANTS)
        if(NOT TARGET BlitScene3D_${size})
            blit_scene_3d_library(BlitScene3D_${size} Blit3D_${size})
        endif()
    endforeach()
endfunction()

function(blit_enable_scene_3d target)
    blit_scene_3d_targets()
    if(NOT TARGET BlitGameScene3D)
        message(FATAL_ERROR "Create BlitGameScene before enabling a scene-3D game")
    endif()
    target_sources(${target} PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../world/three_d_components.cpp"
        "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../world/physics_3d_components.cpp")
    target_link_libraries(${target} BlitGameScene3D)
    target_compile_definitions(${target} PRIVATE BLIT_SCENE_3D=1)
endfunction()
