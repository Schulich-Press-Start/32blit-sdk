cmake_minimum_required(VERSION 3.21)
project(32blit-editor LANGUAGES CXX)

if(EMSCRIPTEN)
  enable_language(C)
  set(editor_target 32blit-editor-web)
else()
  set(editor_target 32blit-editor)
  if(WIN32)
    find_package(SDL2 2.24 CONFIG REQUIRED) # Windows per-monitor DPI hint
  else()
    find_package(SDL2 2.0.18 CONFIG REQUIRED)
  endif()
  find_package(Threads REQUIRED)
endif()

if(POLICY CMP0135)
  cmake_policy(SET CMP0135 NEW)
endif()
include(FetchContent)
FetchContent_Declare(imgui
  # v1.91.9b-docking
  URL https://codeload.github.com/ocornut/imgui/tar.gz/refs/tags/v1.91.9b-docking
  DOWNLOAD_NAME imgui.tar.gz
  URL_HASH SHA256=466fdef9b18de15f0bb6e288e3d00ffa3d82200ec458ce5e4f724a161d9528a5
)
include(../libs/game_scene/AssetDependencies.cmake)
FetchContent_MakeAvailable(imgui nlohmann_json stb)

if(EMSCRIPTEN)
  FetchContent_Declare(miniz
    # 3.1.1
    URL https://codeload.github.com/richgel999/miniz/tar.gz/refs/tags/3.1.1
    DOWNLOAD_NAME miniz.tar.gz
    URL_HASH SHA256=8bb29c7bd6f22356e5583e794bed4a0b3e6dfcbcadb49974fc9270ccca1e5557
  )
  FetchContent_MakeAvailable(miniz)
elseif(TARGET SDL2::SDL2)
  set(editor_sdl SDL2::SDL2)
else()
  set(editor_sdl SDL2::SDL2-static)
endif()

add_subdirectory(../libs/world world)
if(NOT EMSCRIPTEN)
  enable_language(C)
  add_subdirectory(../3rd-party third-party)
  add_subdirectory(../32blit engine)
  target_compile_features(BlitEngine PUBLIC cxx_std_17)
  add_subdirectory(../libs/three_d three-d)
  include(../libs/game_scene/UiScreen.cmake)
  blit_ui_screen_target()
  include(../libs/game_scene/Scene3D.cmake)
  blit_scene_3d_targets()
endif()

add_executable(${editor_target}
  main.cpp
  appearance.cpp
  project.cpp
  documents.cpp
  font_workspace.cpp
  ui_preview.cpp
  scene_canvas.cpp
  scene_preview.cpp
  preview_image.cpp
  tile_preview.cpp
  tileset_assets.cpp
  sprite_assets.cpp
  vfx_preview.cpp
  ../libs/world/three_d_components.cpp
  ../libs/world/physics_3d_components.cpp
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp
  ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
)
target_compile_features(${editor_target} PRIVATE cxx_std_17)
target_compile_definitions(${editor_target} PRIVATE SDL_MAIN_HANDLED)
target_include_directories(${editor_target} PRIVATE ${imgui_SOURCE_DIR} ${stb_SOURCE_DIR} ../libs/game_scene ../32blit)
target_link_libraries(${editor_target} PRIVATE BlitWorld nlohmann_json::nlohmann_json)

if(EMSCRIPTEN)
  target_sources(${editor_target} PRIVATE ../libs/game_scene/font_asset.cpp ../32blit/graphics/font.cpp ../32blit/types/map.cpp)
  target_sources(${editor_target} PRIVATE ../32blit/engine/particle.cpp)
  target_sources(${editor_target} PRIVATE ../libs/game_scene/map_compositor.cpp
    ../32blit/graphics/surface.cpp ../32blit/graphics/primitive.cpp ../32blit/graphics/sprite.cpp
    ../32blit/graphics/blend.cpp ../32blit/graphics/color.cpp ../32blit/types/vec2.cpp ../32blit/types/mat3.cpp)
  set(web_shell ${CMAKE_CURRENT_SOURCE_DIR}/web_shell.html)
  set(web_script ${CMAKE_CURRENT_SOURCE_DIR}/web_shell.js)
  set_target_properties(${editor_target} PROPERTIES SUFFIX ".html" LINK_DEPENDS "${web_shell};${web_script}")
  target_sources(${editor_target} PRIVATE web_project.cpp)
  target_compile_options(BlitWorld PRIVATE -fexceptions)
  target_compile_options(${editor_target} PRIVATE -sUSE_SDL=2 -fexceptions)
  target_link_libraries(${editor_target} PRIVATE miniz)
  target_link_options(${editor_target} PRIVATE
    -fexceptions -sUSE_SDL=2 -sENVIRONMENT=web -sALLOW_MEMORY_GROWTH=1 -sSTACK_SIZE=1048576
    -sEXPORTED_RUNTIME_METHODS=ccall,FS
    "SHELL:--shell-file \"${web_shell}\"" "SHELL:--pre-js \"${web_script}\""
  )
else()
  get_filename_component(editor_source_sdk "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
  target_compile_definitions(${editor_target} PRIVATE "BLIT_EDITOR_SOURCE_SDK=\"${editor_source_sdk}\"")
  target_link_libraries(${editor_target} PRIVATE BlitUiScreen)
  target_sources(${editor_target} PRIVATE bridge_client.cpp process.cpp scene_rename.cpp)
  target_sources(${editor_target} PRIVATE sdk_api.cpp three_d_preview.cpp three_d_documents.cpp project_references.cpp three_d_grid.cpp three_d_rotation.cpp three_d_game_frame.cpp)
  target_sources(${editor_target} PRIVATE three_d_transform.cpp)
  target_link_libraries(${editor_target} PRIVATE BlitScene3D BlitObjImport)
  target_link_libraries(${editor_target} PRIVATE ${editor_sdl} Threads::Threads)
  option(BLIT_EDITOR_TESTS "Build native 3D editor interaction tests" OFF)
  if(BLIT_EDITOR_TESTS)
    enable_testing()
    add_executable(asset_path_test tests/asset_path_test.cpp)
    target_compile_features(asset_path_test PRIVATE cxx_std_17)
    add_test(NAME Editor.AssetPathSuggestion COMMAND asset_path_test)
    add_executable(three_d_transform_test tests/three_d_transform_test.cpp three_d_transform.cpp three_d_rotation.cpp
      ../libs/world/three_d_components.cpp ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
      ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
    target_compile_features(three_d_transform_test PRIVATE cxx_std_17)
    target_include_directories(three_d_transform_test PRIVATE ${imgui_SOURCE_DIR})
    target_link_libraries(three_d_transform_test PRIVATE BlitWorld)
    add_test(NAME Editor3D.TransformInteraction COMMAND three_d_transform_test)
    add_executable(project_resolution_test tests/project_resolution_test.cpp project.cpp process.cpp sdk_api.cpp
      ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp
      ${imgui_SOURCE_DIR}/imgui_tables.cpp ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
    target_compile_features(project_resolution_test PRIVATE cxx_std_17)
    target_include_directories(project_resolution_test PRIVATE ${imgui_SOURCE_DIR})
    target_link_libraries(project_resolution_test PRIVATE BlitWorld BlitProjectAssets nlohmann_json::nlohmann_json Threads::Threads)
    add_test(NAME Editor.ProjectResolution COMMAND project_resolution_test)
    add_executable(scene_metadata_test tests/scene_metadata_test.cpp ../libs/world/three_d_components.cpp)
    target_compile_features(scene_metadata_test PRIVATE cxx_std_17)
    target_link_libraries(scene_metadata_test PRIVATE BlitWorld nlohmann_json::nlohmann_json)
    add_test(NAME Editor.SceneMetadata COMMAND scene_metadata_test)
    add_executable(tile_tools_test tests/tile_tools_test.cpp)
    target_compile_features(tile_tools_test PRIVATE cxx_std_17)
    target_link_libraries(tile_tools_test PRIVATE BlitWorld)
    add_test(NAME Editor.TileTools COMMAND tile_tools_test)
    add_executable(project_files_test tests/project_files_test.cpp)
    target_compile_features(project_files_test PRIVATE cxx_std_17)
    target_link_libraries(project_files_test PRIVATE BlitWorld)
    add_test(NAME Editor.ProjectFiles COMMAND project_files_test)
    add_executable(numeric_field_test tests/numeric_field_test.cpp
      ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
      ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp)
    target_compile_features(numeric_field_test PRIVATE cxx_std_17)
    target_include_directories(numeric_field_test PRIVATE ${imgui_SOURCE_DIR})
    target_link_libraries(numeric_field_test PRIVATE BlitWorld)
    add_test(NAME Editor.NumericField COMMAND numeric_field_test)
    add_executable(component_draft_test tests/component_draft_test.cpp ../libs/world/three_d_components.cpp)
    target_compile_features(component_draft_test PRIVATE cxx_std_17)
    target_link_libraries(component_draft_test PRIVATE BlitWorld nlohmann_json::nlohmann_json)
    add_test(NAME Editor.ComponentDraft COMMAND component_draft_test)
    add_executable(map_edit_test tests/map_edit_test.cpp sdk_api.cpp)
    target_compile_features(map_edit_test PRIVATE cxx_std_17)
    target_link_libraries(map_edit_test PRIVATE BlitWorld BlitEngine nlohmann_json::nlohmann_json)
    add_test(NAME Editor.MapEditing COMMAND map_edit_test)
    add_executable(tile_preview_test tests/tile_preview_test.cpp tile_preview.cpp preview_image.cpp sdk_api.cpp
      ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
      ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
      ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp)
    target_compile_features(tile_preview_test PRIVATE cxx_std_17)
    target_include_directories(tile_preview_test PRIVATE ${imgui_SOURCE_DIR} ${stb_SOURCE_DIR})
    target_link_libraries(tile_preview_test PRIVATE BlitProjectAssets ${editor_sdl} nlohmann_json::nlohmann_json)
    add_test(NAME Editor.TilePreviewPixels COMMAND tile_preview_test)
    add_executable(numeric_expression_test tests/numeric_expression_test.cpp)
    target_compile_features(numeric_expression_test PRIVATE cxx_std_17)
    target_link_libraries(numeric_expression_test PRIVATE BlitWorld)
    add_test(NAME Editor.NumericExpression COMMAND numeric_expression_test)
    add_executable(layout_math_test tests/layout_math_test.cpp)
    target_compile_features(layout_math_test PRIVATE cxx_std_17)
    add_test(NAME Editor.LayoutMath COMMAND layout_math_test)
    add_executable(log_level_test tests/log_level_test.cpp)
    target_compile_features(log_level_test PRIVATE cxx_std_17)
    add_test(NAME Editor.LogLevel COMMAND log_level_test)
  endif()
endif()

if(WIN32)
  enable_language(RC)
  target_sources(32blit-editor PRIVATE editor.rc)
  target_link_libraries(32blit-editor PRIVATE ws2_32 comdlg32 ole32 uuid)
  get_target_property(editor_sdl_type ${editor_sdl} TYPE)
  if(editor_sdl_type STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET 32blit-editor POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:${editor_sdl}> $<TARGET_FILE_DIR:32blit-editor>
      VERBATIM
    )
  endif()
endif()
