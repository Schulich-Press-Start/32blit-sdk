function(blit_ui_screen_target)
    if(TARGET BlitUiScreen)
        return()
    endif()
    set(ui_sdk "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    include("${ui_sdk}/ProjectAssets.cmake")
    blit_project_assets_target()
    add_library(BlitUiScreen STATIC
        "${ui_sdk}/ui_screen.cpp" "${ui_sdk}/font_asset.cpp" "${ui_sdk}/world_ui_panel.cpp"
        "${ui_sdk}/screen_ui.cpp")
    target_compile_features(BlitUiScreen PUBLIC cxx_std_17)
    target_include_directories(BlitUiScreen PUBLIC "${ui_sdk}")
    target_link_libraries(BlitUiScreen PUBLIC BlitProjectAssets)
endfunction()
