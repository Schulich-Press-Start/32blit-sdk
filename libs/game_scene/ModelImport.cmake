# Host-only model import (OBJ/MTL, glTF 2.0, FBX) for the editor and its tests.
# Games never link this: they load the native meshes it writes.
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()

FetchContent_Declare(cgltf
    # v1.15, MIT
    URL https://codeload.github.com/jkuhlmann/cgltf/tar.gz/refs/tags/v1.15
    DOWNLOAD_NAME cgltf.tar.gz
    URL_HASH SHA256=84e352092e5cd6aab7f66de62ddb66beb5e6f18d412ca9d12950d7a55bfef25a)
FetchContent_Declare(ufbx
    # v0.24.0, MIT
    URL https://codeload.github.com/ufbx/ufbx/tar.gz/refs/tags/v0.24.0
    DOWNLOAD_NAME ufbx.tar.gz
    URL_HASH SHA256=88905580adc06bac03540c5b9bb0320227983ae8314278578d27651cd83999f6)

function(blit_model_import_target)
    if(TARGET BlitModelImport)
        return()
    endif()
    set(scene_sdk "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    # Neither release ships a CMakeLists.txt, so this only downloads the sources.
    FetchContent_MakeAvailable(cgltf ufbx)
    add_library(BlitModelImport STATIC
        "${scene_sdk}/model_import.cpp"
        "${scene_sdk}/obj_import.cpp"
        "${scene_sdk}/gltf_import.cpp"
        "${scene_sdk}/fbx_import.cpp"
        "${ufbx_SOURCE_DIR}/ufbx.c")
    target_compile_features(BlitModelImport PUBLIC cxx_std_17)
    target_include_directories(BlitModelImport PUBLIC "${scene_sdk}")
    target_include_directories(BlitModelImport SYSTEM PRIVATE "${cgltf_SOURCE_DIR}" "${ufbx_SOURCE_DIR}")
    target_link_libraries(BlitModelImport PUBLIC BlitProjectAssets)
    if(MSVC)
        # cgltf's unused file loader calls fopen.
        set_source_files_properties("${scene_sdk}/gltf_import.cpp" PROPERTIES COMPILE_DEFINITIONS _CRT_SECURE_NO_WARNINGS)
    endif()
endfunction()
