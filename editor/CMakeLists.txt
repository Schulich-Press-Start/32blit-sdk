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
  # The 3D viewport can switch render size at run time, so the size-dependent 3D layer is compiled once per size.
  set(editor_render_sizes 160x120 320x240 480x272 640x480)
  set(BLIT3D_RENDER_VARIANTS ${editor_render_sizes})
  add_subdirectory(../libs/three_d three-d)
  include(../libs/game_scene/UiScreen.cmake)
  blit_ui_screen_target()
  include(../libs/game_scene/Scene3D.cmake)
  blit_scene_3d_variant_targets()
  # three_d_variant_size.cpp is compiled per size against that size's scene layer, PRIVATE so no size's namespace
  # reaches shared code; three_d_variant.cpp lists the sizes for the rest of the editor.
  set(editor_render_list "")
  foreach(size IN LISTS editor_render_sizes)
    string(REPLACE "x" ", " dimensions ${size})
    string(APPEND editor_render_list "BLIT_EDITOR_RENDER_VARIANT(v${size}, ${dimensions})\n")
    add_library(EditorPreview3D_${size} STATIC three_d_variant_size.cpp)
    target_compile_features(EditorPreview3D_${size} PRIVATE cxx_std_17)
    target_link_libraries(EditorPreview3D_${size} PRIVATE BlitScene3D_${size})
  endforeach()
  file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/generated/three_d_variant_list.inc" CONTENT "${editor_render_list}")
  if(NOT "${BLIT3D_WIDTH}x${BLIT3D_HEIGHT}" IN_LIST editor_render_sizes)
    message(FATAL_ERROR "BLIT3D_WIDTH x BLIT3D_HEIGHT must be one of the editor's render sizes")
  endif()
  add_library(EditorPreview3D STATIC three_d_variant.cpp)
  target_compile_features(EditorPreview3D PUBLIC cxx_std_17)
  target_include_directories(EditorPreview3D PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
  # A project without a saved 3D resolution builds at the SDK's configured size, so Auto previews at it too.
  target_compile_definitions(EditorPreview3D PRIVATE
    BLIT_EDITOR_DEFAULT_RENDER_WIDTH=${BLIT3D_WIDTH} BLIT_EDITOR_DEFAULT_RENDER_HEIGHT=${BLIT3D_HEIGHT})
  list(TRANSFORM editor_render_sizes PREPEND EditorPreview3D_ OUTPUT_VARIABLE editor_render_libraries)
  target_link_libraries(EditorPreview3D PUBLIC BlitWorld BlitProjectAssets BlitUiScreen PRIVATE ${editor_render_libraries})
  include(../libs/game_scene/ModelImport.cmake)
  blit_model_import_target()
endif()

# ImGui core shared by the editor and its widget tests; the SDL backends are added only where a window or renderer is used.
set(editor_imgui_sources
  ${imgui_SOURCE_DIR}/imgui.cpp
  ${imgui_SOURCE_DIR}/imgui_draw.cpp
  ${imgui_SOURCE_DIR}/imgui_tables.cpp
  ${imgui_SOURCE_DIR}/imgui_widgets.cpp
  ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
)

add_executable(${editor_target}
  main.cpp
  editor_app.cpp
  editor_commands.cpp
  editor_menus.cpp
  editor_project_settings.cpp
  editor_scene_tabs.cpp
  workspace.cpp
  appearance.cpp
  project.cpp
  documents.cpp
  font_workspace.cpp
  ui_preview.cpp
  scene_canvas.cpp
  collision_tools_2d.cpp
  prefab_view.cpp
  scene_preview.cpp
  component_help.cpp
  component_setup.cpp
  scene_assets.cpp
  scene_field_widgets.cpp
  scene_inspector.cpp
  scene_map_layers.cpp
  scene_map_paint.cpp
  scene_objects.cpp
  scene_viewport.cpp
  preview_image.cpp
  tile_preview.cpp
  tileset_assets.cpp
  sprite_assets.cpp
  effect_editor.cpp
  vfx_preview.cpp
  vfx3d_preview.cpp
  vfx3d_starts.cpp
  bindings_document.cpp
  input_panel.cpp
  ../libs/world/input_bindings.cpp
  ../libs/world/input_names_sdl.cpp
  ../libs/world/three_d_components.cpp
  ../libs/world/physics_3d_components.cpp
  ${editor_imgui_sources}
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
  ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp
)
target_compile_features(${editor_target} PRIVATE cxx_std_17)
target_compile_definitions(${editor_target} PRIVATE SDL_MAIN_HANDLED)
target_include_directories(${editor_target} PRIVATE ${imgui_SOURCE_DIR} ${stb_SOURCE_DIR} ../libs/game_scene ../32blit)
target_link_libraries(${editor_target} PRIVATE BlitWorld nlohmann_json::nlohmann_json)
include(../libs/licenses/Licenses.cmake)
blit_licenses(${editor_target} NO_INSTALL NOTICES imgui stb)

if(EMSCRIPTEN)
  target_sources(${editor_target} PRIVATE ../libs/game_scene/font_asset.cpp ../libs/game_scene/project_path.cpp ../32blit/graphics/font.cpp ../32blit/types/map.cpp)
  target_sources(${editor_target} PRIVATE ../32blit/engine/particle.cpp ../libs/three_d/particle_presets_3d.cpp)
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
  # A developer build falls back to the checkout it was built from. Packaged kits turn this off, so the exe holds no
  # build-machine path and finds its SDK beside the editor or in 32BLIT_DIR.
  option(BLIT_EDITOR_EMBED_SOURCE_SDK "Fall back to this checkout's SDK when none is beside the editor or in 32BLIT_DIR" ON)
  set(editor_source_sdk "")
  if(BLIT_EDITOR_EMBED_SOURCE_SDK)
    get_filename_component(editor_source_sdk "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
  endif()
  target_compile_definitions(${editor_target} PRIVATE "BLIT_EDITOR_SOURCE_SDK=\"${editor_source_sdk}\"")
  target_link_libraries(${editor_target} PRIVATE BlitUiScreen)
  target_sources(${editor_target} PRIVATE frame_pacing.cpp file_watcher.cpp bridge_client.cpp build_state.cpp process.cpp scene_rename.cpp three_d_zone_overlay.cpp)
  target_sources(${editor_target} PRIVATE editor_game.cpp editor_layout.cpp editor_leave.cpp editor_light_bake.cpp light_bake.cpp ../libs/game_scene/day_cycle_3d.cpp
    editor_project_dialogs.cpp editor_project_rename.cpp editor_safety_copies.cpp safety_copies.cpp safety_copy_documents.cpp)
  target_include_directories(${editor_target} PRIVATE ../libs/three_d)
  target_sources(${editor_target} PRIVATE sdk_api.cpp three_d_preview.cpp three_d_documents.cpp project_references.cpp three_d_grid.cpp three_d_rotation.cpp three_d_game_frame.cpp)
  target_sources(${editor_target} PRIVATE three_d_transform.cpp shapes_3d.cpp animation_preview.cpp
    collision_shape_3d.cpp collision_fit_3d.cpp collision_handles_3d.cpp collision_tools_3d.cpp prefab_scene.cpp)
  target_link_libraries(${editor_target} PRIVATE EditorPreview3D BlitModelImport)
  target_link_libraries(${editor_target} PRIVATE ${editor_sdl} Threads::Threads)
  option(BLIT_EDITOR_TESTS "Build native 3D editor interaction tests" OFF)
  if(BLIT_EDITOR_TESTS)
    enable_testing()
    # One test binary per editor module, registered as Editor.<name>. Tests include tests/check.hpp, so every binary
    # sees the editor, ImGui and stb headers.
    function(editor_test name)
      cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;LIBS")
      set(target "editor_test_${name}")
      add_executable(${target} ${arg_SOURCES})
      target_compile_features(${target} PRIVATE cxx_std_17)
      target_include_directories(${target} PRIVATE ${imgui_SOURCE_DIR} ${stb_SOURCE_DIR})
      target_link_libraries(${target} PRIVATE ${arg_LIBS})
      add_test(NAME Editor.${name} COMMAND ${target})
    endfunction()
    editor_test(AssetPathSuggestion SOURCES tests/asset_path_test.cpp LIBS BlitWorld)
    editor_test(Transform3DInteraction
      SOURCES tests/three_d_transform_test.cpp three_d_transform.cpp three_d_rotation.cpp
        ../libs/world/three_d_components.cpp ${editor_imgui_sources}
      LIBS BlitWorld)
    editor_test(ProjectResolution
      SOURCES tests/project_resolution_test.cpp project.cpp build_state.cpp process.cpp sdk_api.cpp ${editor_imgui_sources}
      LIBS BlitWorld BlitProjectAssets nlohmann_json::nlohmann_json Threads::Threads)
    editor_test(BuildState SOURCES tests/build_state_test.cpp build_state.cpp)
    editor_test(SceneMetadata SOURCES tests/scene_metadata_test.cpp ../libs/world/three_d_components.cpp
      LIBS BlitWorld nlohmann_json::nlohmann_json)
    editor_test(SceneRename SOURCES tests/scene_rename_test.cpp scene_rename.cpp LIBS BlitWorld nlohmann_json::nlohmann_json)
    editor_test(EntityReference SOURCES tests/entity_reference_test.cpp ../libs/world/three_d_components.cpp
      LIBS BlitWorld nlohmann_json::nlohmann_json)
    editor_test(ComponentHelp SOURCES tests/component_help_test.cpp component_help.cpp
        ../libs/world/three_d_components.cpp ../libs/world/physics_3d_components.cpp
      LIBS BlitWorld)
    editor_test(ComponentSetup SOURCES tests/component_setup_test.cpp component_setup.cpp
        ../libs/world/three_d_components.cpp ../libs/world/physics_3d_components.cpp
      LIBS BlitWorld nlohmann_json::nlohmann_json)
    editor_test(LightBake SOURCES tests/light_bake_test.cpp light_bake.cpp ../libs/game_scene/day_cycle_3d.cpp component_setup.cpp process.cpp
        ../libs/world/three_d_components.cpp ../libs/world/physics_3d_components.cpp
      LIBS BlitWorld nlohmann_json::nlohmann_json Threads::Threads)
    target_include_directories(editor_test_LightBake PRIVATE ../libs/three_d)
    editor_test(EntityPlacement SOURCES tests/entity_placement_test.cpp LIBS BlitWorld)
    editor_test(Shapes3D SOURCES tests/shapes_3d_test.cpp shapes_3d.cpp ../libs/world/physics_3d_components.cpp
      LIBS BlitWorld nlohmann_json::nlohmann_json)
    editor_test(EffectStarts SOURCES tests/effect_starts_test.cpp vfx3d_starts.cpp sdk_api.cpp ../libs/three_d/particle_presets_3d.cpp
        ../libs/world/three_d_components.cpp
      LIBS BlitWorld BlitProjectAssets nlohmann_json::nlohmann_json)
    target_include_directories(editor_test_EffectStarts PRIVATE ../libs/game_scene ../32blit)
    editor_test(TextHistory SOURCES tests/text_history_test.cpp)
    editor_test(TileTools SOURCES tests/tile_tools_test.cpp LIBS BlitWorld)
    editor_test(ProjectFiles SOURCES tests/project_files_test.cpp LIBS BlitWorld)
    editor_test(TextFile SOURCES tests/text_file_test.cpp)
    editor_test(Workspace SOURCES tests/workspace_test.cpp workspace.cpp ${editor_imgui_sources}
      LIBS nlohmann_json::nlohmann_json)
    editor_test(NumericField SOURCES tests/numeric_field_test.cpp ${editor_imgui_sources} LIBS BlitWorld)
    editor_test(PopupList SOURCES tests/popup_list_test.cpp ${editor_imgui_sources} LIBS BlitWorld)
    editor_test(ComponentDraft SOURCES tests/component_draft_test.cpp ../libs/world/three_d_components.cpp
      LIBS BlitWorld nlohmann_json::nlohmann_json)
    editor_test(RagdollInspector SOURCES tests/ragdoll_inspector_test.cpp ../libs/world/three_d_components.cpp
      LIBS BlitWorld nlohmann_json::nlohmann_json)
    editor_test(SkyInspector SOURCES tests/sky_inspector_test.cpp ../libs/world/three_d_components.cpp LIBS BlitWorld)
    editor_test(BridgeClient SOURCES tests/bridge_client_test.cpp bridge_client.cpp
      LIBS nlohmann_json::nlohmann_json Threads::Threads $<$<PLATFORM_ID:Windows>:ws2_32>)
    editor_test(MapEditing SOURCES tests/map_edit_test.cpp sdk_api.cpp LIBS BlitWorld BlitEngine nlohmann_json::nlohmann_json)
    editor_test(TilePreviewPixels
      SOURCES tests/tile_preview_test.cpp tile_preview.cpp preview_image.cpp sdk_api.cpp ${editor_imgui_sources}
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp
      LIBS BlitProjectAssets ${editor_sdl} nlohmann_json::nlohmann_json)
    editor_test(NumericExpression SOURCES tests/numeric_expression_test.cpp LIBS BlitWorld)
    editor_test(LayoutMath SOURCES tests/layout_math_test.cpp)
    editor_test(ColorPicker SOURCES tests/color_picker_test.cpp)
    editor_test(CanvasView SOURCES tests/canvas_view_test.cpp)
    editor_test(LogLevel SOURCES tests/log_level_test.cpp)
    editor_test(FramePacing
      SOURCES tests/frame_pacing_test.cpp frame_pacing.cpp file_watcher.cpp bridge_client.cpp
      LIBS BlitWorld ${editor_sdl} nlohmann_json::nlohmann_json Threads::Threads)
    if(WIN32)
      target_link_libraries(editor_test_FramePacing PRIVATE ws2_32)
    endif()
    editor_test(DocumentCommands SOURCES tests/document_commands_test.cpp)
    editor_test(SafetyCopies SOURCES tests/safety_copies_test.cpp safety_copies.cpp
      LIBS BlitWorld nlohmann_json::nlohmann_json Threads::Threads)
    editor_test(UnsavedClosePrompt SOURCES tests/unsaved_close_prompt_test.cpp ${editor_imgui_sources})
    editor_test(TilesetHistory SOURCES tests/tileset_history_test.cpp LIBS BlitWorld nlohmann_json::nlohmann_json)
    editor_test(InputBindings
      SOURCES tests/bindings_document_test.cpp bindings_document.cpp ../libs/world/input_bindings.cpp ../libs/world/input_names_sdl.cpp
      LIBS ${editor_sdl} nlohmann_json::nlohmann_json)
    target_include_directories(editor_test_InputBindings PRIVATE ../32blit)
    editor_test(ThreeDVariants
      SOURCES tests/three_d_variant_test.cpp sdk_api.cpp three_d_zone_overlay.cpp ../libs/world/three_d_components.cpp ../libs/world/physics_3d_components.cpp
        ${editor_imgui_sources}
      LIBS EditorPreview3D BlitEngine)
    editor_test(AnimationPreview
      SOURCES tests/animation_preview_test.cpp animation_preview.cpp sdk_api.cpp ../libs/world/three_d_components.cpp ../libs/world/physics_3d_components.cpp
        ${editor_imgui_sources}
      LIBS EditorPreview3D BlitEngine)
    # Against the running game, so it links one size of the scene layer itself.
    editor_test(CollisionShape
      SOURCES tests/collision_shape_test.cpp collision_shape_3d.cpp sdk_api.cpp ../libs/world/three_d_components.cpp ../libs/world/physics_3d_components.cpp
      LIBS BlitScene3D_160x120 BlitEngine)
    editor_test(CollisionFit
      SOURCES tests/collision_fit_test.cpp collision_fit_3d.cpp sdk_api.cpp ../libs/world/three_d_components.cpp ../libs/world/physics_3d_components.cpp
      LIBS BlitProjectAssets)
    editor_test(CollisionHandles
      SOURCES tests/collision_handles_test.cpp collision_handles_3d.cpp ../libs/world/three_d_components.cpp ../libs/world/physics_3d_components.cpp
        ${editor_imgui_sources}
      LIBS BlitWorld)
    editor_test(ThreeDDescriptorSave SOURCES tests/three_d_descriptor_test.cpp sdk_api.cpp LIBS BlitProjectAssets)
  endif()
endif()

if(WIN32)
  enable_language(RC)
  target_sources(32blit-editor PRIVATE editor.rc)
  target_link_libraries(32blit-editor PRIVATE ws2_32 comdlg32 ole32 shell32 uuid dwmapi)
  get_target_property(editor_sdl_type ${editor_sdl} TYPE)
  if(editor_sdl_type STREQUAL "SHARED_LIBRARY")
    add_custom_command(TARGET 32blit-editor POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_FILE:${editor_sdl}> $<TARGET_FILE_DIR:32blit-editor>
      VERBATIM
    )
  endif()
endif()

# The whole editor without its main(), for flows that cross modules. The tests link the editor's own objects, so nothing
# is compiled twice.
if(BLIT_EDITOR_TESTS AND NOT EMSCRIPTEN)
  get_target_property(editor_libraries 32blit-editor LINK_LIBRARIES)
  get_target_property(editor_includes 32blit-editor INCLUDE_DIRECTORIES)
  function(whole_editor_test name source)
    editor_test(${name}
      SOURCES ${source} "$<FILTER:$<TARGET_OBJECTS:32blit-editor>,EXCLUDE,[/\\\\]main\\.(cpp\\.)?ob?j?$>"
      LIBS ${editor_libraries})
    add_dependencies(editor_test_${name} 32blit-editor)
    target_include_directories(editor_test_${name} PRIVATE ${editor_includes})
    target_compile_definitions(editor_test_${name} PRIVATE SDL_MAIN_HANDLED
      "BLIT_EDITOR_TEST_REGISTRY=\"${CMAKE_CURRENT_SOURCE_DIR}/../examples/three-d-workshop/registry.json\"")
  endfunction()
  whole_editor_test(EditorFlows tests/editor_flows_test.cpp)
  whole_editor_test(UnsavedWork tests/unsaved_work_test.cpp)
  whole_editor_test(EffectEditor tests/effect_editor_test.cpp)
endif()
