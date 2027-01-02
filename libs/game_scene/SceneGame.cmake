# Sets output to TRUE when a directory or its children have a custom target whose inputs the SDK does not know.
function(_blit_find_custom_targets directory output)
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(candidate IN LISTS targets)
        get_target_property(type ${candidate} TYPE)
        get_target_property(tracked ${candidate} BLIT_TRACKED_INPUTS)
        if(type STREQUAL "UTILITY" AND NOT tracked)
            set(${output} TRUE PARENT_SCOPE)
            return()
        endif()
    endforeach()
    get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(child IN LISTS children)
        _blit_find_custom_targets("${child}" found)
        if(found)
            set(${output} TRUE PARENT_SCOPE)
            return()
        endif()
    endforeach()
endfunction()

# Lets the editor skip MSBuild, or build only the game target, when it knows from MSBuild's tracking logs that
# nothing else changed: it then runs this script to synchronize the scene data. A project with its own custom targets
# gets no script, so it is always built in full.
function(_blit_write_stage_script target project_root)
    _blit_find_custom_targets("${CMAKE_SOURCE_DIR}" custom)
    if(NOT custom)
        file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/blit-stage-${target}-$<CONFIG>.cmake" CONTENT
"set(project_root [==[${project_root}]==])
set(destination [==[$<TARGET_FILE_DIR:${target}>/data]==])
include([==[${CMAKE_CURRENT_FUNCTION_LIST_DIR}/StageScene.cmake]==])
include([==[${CMAKE_BINARY_DIR}/licenses/${target}-$<CONFIG>.cmake]==])
")
    endif()
endfunction()

# blit_scene_game(game [THREE_D] [PRECOMPILED_HEADERS] SOURCES game.cpp [more.cpp ...])
#
# PRECOMPILED_HEADERS compiles the SDK's headers once per project, which halves the time to rebuild an edited source in
# Visual Studio Debug builds. It includes game_scene.hpp (and scene_3d_game.hpp with THREE_D) before every C++ source,
# so a project opts in: a source that defines a macro for a standard header must not depend on coming first.
function(blit_scene_game target)
    if(CMAKE_MINIMUM_REQUIRED_VERSION VERSION_LESS 3.21)
        message(FATAL_ERROR "blit_scene_game requires cmake_minimum_required(VERSION 3.21) or later")
    endif()
    if((NOT TARGET BlitHalSDL AND NOT TARGET BlitHalLinux) OR EMSCRIPTEN OR ANDROID)
        message(FATAL_ERROR "blit_scene_game requires a desktop SDL or native Linux filesystem build")
    endif()
    cmake_parse_arguments(PARSE_ARGV 1 game "THREE_D;PRECOMPILED_HEADERS" "" "SOURCES")
    if(NOT game_SOURCES OR game_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "Usage: blit_scene_game(target [THREE_D] [PRECOMPILED_HEADERS] SOURCES game.cpp [more.cpp ...])")
    endif()

    set(scene_sdk "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
    if(NOT TARGET BlitGameScene)
        add_subdirectory("${scene_sdk}" "${CMAKE_BINARY_DIR}/libs/game_scene" EXCLUDE_FROM_ALL)
    endif()
    if(BLIT_SCENE_PROJECT_DIR)
        file(REAL_PATH "${BLIT_SCENE_PROJECT_DIR}" project_root BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}")
    else()
        set(project_root "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
    if(NOT EXISTS "${project_root}/blit-project.json")
        message(FATAL_ERROR "Missing ${project_root}/blit-project.json (the scene project's root manifest)")
    endif()

    blit_executable(${target} ${game_SOURCES})
    target_link_libraries(${target} BlitGameScene)
    if(game_THREE_D)
        include("${scene_sdk}/Scene3D.cmake")
        blit_enable_scene_3d(${target})
    endif()
    # Only where students rebuild: release and cross builds keep their compiler command lines.
    if(game_PRECOMPILED_HEADERS AND MSVC)
        target_precompile_headers(${target} PRIVATE "$<$<AND:$<CONFIG:Debug>,$<COMPILE_LANGUAGE:CXX>>:<game_scene.hpp$<ANGLE-R>>")
        if(game_THREE_D)
            target_precompile_headers(${target} PRIVATE "$<$<AND:$<CONFIG:Debug>,$<COMPILE_LANGUAGE:CXX>>:<scene_3d_game.hpp$<ANGLE-R>>")
        endif()
    endif()
    set_target_properties(${target} PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${project_root}")
    if(game_THREE_D)
        # The desktop panel is 320x240 by default, which the screen of a 3D game may not fit.
        math(EXPR panel_width "${BLIT3D_WIDTH} * ${BLIT3D_OUTPUT_SCALE}")
        math(EXPR panel_height "${BLIT3D_HEIGHT} * ${BLIT3D_OUTPUT_SCALE}")
        set_target_properties(${target} PROPERTIES VS_DEBUGGER_COMMAND_ARGUMENTS "--panel ${panel_width}x${panel_height}")
    endif()
    if(WIN32)
        # Match the editor's path for multi-config VS and single-config Ninja.
        set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/$<CONFIG>")
    endif()

    # NOT POST_BUILD: pressing Build after editing/removing only art must sync
    # even when the executable itself is already up to date. CMP0112 NEW keeps
    # TARGET_FILE_DIR from implicitly depending on the executable (a cycle).
    add_custom_target(${target}_scene_data
        COMMAND "${CMAKE_COMMAND}" "-Dproject_root=${project_root}" "-Ddestination=$<TARGET_FILE_DIR:${target}>/data"
            -P "${scene_sdk}/StageScene.cmake"
        COMMENT "Synchronizing ${target} scene data" VERBATIM)
    set_target_properties(${target}_scene_data PROPERTIES BLIT_TRACKED_INPUTS TRUE)
    add_dependencies(${target} ${target}_scene_data)
    if(CMAKE_GENERATOR MATCHES "^Visual Studio")
        file(GLOB stale "${CMAKE_BINARY_DIR}/blit-stage-${target}-*.cmake")
        if(stale)
            file(REMOVE ${stale})
        endif()
        # The script runs StageScene.cmake, so a build must notice when an SDK update changes it.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${scene_sdk}/StageScene.cmake")
        # After the whole project, so that custom targets created later count too.
        cmake_language(EVAL CODE "cmake_language(DEFER DIRECTORY [==[${CMAKE_SOURCE_DIR}]==]
            CALL _blit_write_stage_script [==[${target}]==] [==[${project_root}]==])")
    endif()

    set(install_data bin/data)
    if(APPLE)
        set(install_data "bin/$<TARGET_FILE_BASE_NAME:${target}>.app/Contents/MacOS/data")
    endif()
    # Read the source at install time, including changes since the last build.
    install(CODE "
        set(project_root [==[${project_root}]==])
        set(destination \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${install_data}\")
        include([==[${scene_sdk}/StageScene.cmake]==])")

    if(MSVC)
        # Only release-family MSVC runtimes may be redistributed. Debug builds
        # are for local development with the matching developer tools installed.
        set(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS_SKIP TRUE)
        include(InstallRequiredSystemLibraries)
        if(CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS)
            install(PROGRAMS ${CMAKE_INSTALL_SYSTEM_RUNTIME_LIBS} DESTINATION bin
                CONFIGURATIONS Release RelWithDebInfo MinSizeRel)
        endif()
    elseif(MINGW)
        # UCRT64 SDL can have transitive codec and compiler DLL dependencies.
        # Resolve the executable's actual imports, not a hard-coded DLL list.
        get_filename_component(compiler_bin "${CMAKE_CXX_COMPILER}" DIRECTORY)
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND "${CMAKE_COMMAND}" "-Dexecutable=$<TARGET_FILE:${target}>" "-Ddestination=$<TARGET_FILE_DIR:${target}>"
                "-Dcompiler_bin=${compiler_bin}" "-Dobjdump=${CMAKE_OBJDUMP}" -P "${scene_sdk}/StageMingwRuntime.cmake"
            VERBATIM)
        install(CODE "
            set(executable [==[$<TARGET_FILE:${target}>]==])
            set(compiler_bin [==[${compiler_bin}]==])
            set(objdump [==[${CMAKE_OBJDUMP}]==])
            set(destination \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/bin\")
            include([==[${scene_sdk}/StageMingwRuntime.cmake]==])")
    endif()
endfunction()
