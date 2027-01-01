cmake_minimum_required(VERSION 3.21)
if(BLIT3D_PROFILE_TEST_CHILD)
    set(CMAKE_SOURCE_DIR "${BLIT3D_PROFILE_TEST_ROOT}")
    include("${CMAKE_CURRENT_LIST_DIR}/../RenderProfile.cmake")
    if(NOT BLIT3D_WIDTH STREQUAL EXPECTED_WIDTH OR NOT BLIT3D_HEIGHT STREQUAL EXPECTED_HEIGHT)
        message(FATAL_ERROR "Unexpected compiled profile: ${BLIT3D_WIDTH}x${BLIT3D_HEIGHT}; expected ${EXPECTED_WIDTH}x${EXPECTED_HEIGHT}")
    endif()
    if(DEFINED EXPECTED_GUARD AND NOT BLIT3D_GUARD_BAND STREQUAL EXPECTED_GUARD)
        message(FATAL_ERROR "Unexpected guard band: ${BLIT3D_GUARD_BAND}; expected ${EXPECTED_GUARD}")
    endif()
    if(DEFINED EXPECTED_SCALE AND NOT BLIT3D_OUTPUT_SCALE STREQUAL EXPECTED_SCALE)
        message(FATAL_ERROR "Unexpected output scale: ${BLIT3D_OUTPUT_SCALE}; expected ${EXPECTED_SCALE}")
    endif()
    if(EXISTS "${CMAKE_SOURCE_DIR}/blit-project.json")
        get_property(dependencies DIRECTORY PROPERTY CMAKE_CONFIGURE_DEPENDS)
        if(NOT "${CMAKE_SOURCE_DIR}/blit-project.json" IN_LIST dependencies)
            message(FATAL_ERROR "Manifest was not registered as a configure dependency")
        endif()
    endif()
    return()
endif()

if(NOT BLIT3D_PROFILE_TEST_ROOT)
    message(FATAL_ERROR "Pass BLIT3D_PROFILE_TEST_ROOT for the isolated test fixtures")
endif()
file(MAKE_DIRECTORY "${BLIT3D_PROFILE_TEST_ROOT}")
function(check_profile name manifest initial_width initial_height expected_width expected_height should_succeed)
    set(fixture "${BLIT3D_PROFILE_TEST_ROOT}/${name}")
    file(MAKE_DIRECTORY "${fixture}")
    if(manifest STREQUAL "ABSENT")
        file(REMOVE "${fixture}/blit-project.json")
    else()
        file(WRITE "${fixture}/blit-project.json" "${manifest}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}"
        -DBLIT3D_PROFILE_TEST_CHILD=ON "-DBLIT3D_PROFILE_TEST_ROOT=${fixture}"
        "-DBLIT3D_WIDTH=${initial_width}" "-DBLIT3D_HEIGHT=${initial_height}"
        "-DEXPECTED_WIDTH=${expected_width}" "-DEXPECTED_HEIGHT=${expected_height}"
        -P "${CMAKE_CURRENT_LIST_DIR}/render_profile_test.cmake"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(should_succeed AND NOT result EQUAL 0)
        message(FATAL_ERROR "${name}: ${output}${error}")
    elseif(NOT should_succeed AND result EQUAL 0)
        message(FATAL_ERROR "${name}: invalid manifest was accepted")
    endif()
endfunction()

foreach(pair IN ITEMS "160,120" "320,240" "480,272" "640,480")
    string(REPLACE "," ";" dimensions "${pair}")
    list(GET dimensions 0 width)
    list(GET dimensions 1 height)
    check_profile("explicit-${width}" "{\"render3d\":{\"width\":${width},\"height\":${height}},\"unrelated\":true}"
        320 120 "${width}" "${height}" TRUE)
endforeach()
check_profile(absent ABSENT 320 240 320 240 TRUE)
check_profile(legacy "{\"name\":\"old project\"}" 640 480 640 480 TRUE)
check_profile(invalid-json "{" 160 120 160 120 FALSE)
check_profile(invalid-root "[]" 160 120 160 120 FALSE)
check_profile(null-profile "{\"render3d\":null}" 160 120 160 120 FALSE)
check_profile(array-profile "{\"render3d\":[]}" 160 120 160 120 FALSE)
check_profile(missing-width "{\"render3d\":{\"height\":120}}" 160 120 160 120 FALSE)
check_profile(missing-height "{\"render3d\":{\"width\":160}}" 160 120 160 120 FALSE)
check_profile(string-width "{\"render3d\":{\"width\":\"160\",\"height\":120}}" 160 120 160 120 FALSE)
check_profile(float-width "{\"render3d\":{\"width\":160.0,\"height\":120}}" 160 120 160 120 FALSE)
check_profile(exponent-width "{\"render3d\":{\"width\":1.6e2,\"height\":120}}" 160 120 160 120 FALSE)
check_profile(bool-width "{\"render3d\":{\"width\":true,\"height\":120}}" 160 120 160 120 FALSE)
check_profile(mismatched-pair "{\"render3d\":{\"width\":480,\"height\":480}}" 160 120 160 120 FALSE)
check_profile(unsupported-pair "{\"render3d\":{\"width\":800,\"height\":600}}" 160 120 160 120 FALSE)
check_profile(negative-width "{\"render3d\":{\"width\":-160,\"height\":120}}" 160 120 160 120 FALSE)
check_profile(zero-width "{\"render3d\":{\"width\":0,\"height\":120}}" 160 120 160 120 FALSE)

# render3d.guard_band: optional, 0, 16 or 32, and authoritative whenever render3d is saved.
function(check_guard name manifest initial_guard expected_guard should_succeed)
    set(fixture "${BLIT3D_PROFILE_TEST_ROOT}/${name}")
    file(MAKE_DIRECTORY "${fixture}")
    file(WRITE "${fixture}/blit-project.json" "${manifest}")
    execute_process(COMMAND "${CMAKE_COMMAND}" ${ARGN}
        -DBLIT3D_PROFILE_TEST_CHILD=ON "-DBLIT3D_PROFILE_TEST_ROOT=${fixture}"
        -DBLIT3D_WIDTH=320 -DBLIT3D_HEIGHT=240 "-DBLIT3D_GUARD_BAND=${initial_guard}"
        -DEXPECTED_WIDTH=320 -DEXPECTED_HEIGHT=240 "-DEXPECTED_GUARD=${expected_guard}"
        -P "${CMAKE_CURRENT_LIST_DIR}/render_profile_test.cmake"
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error)
    if(should_succeed AND NOT result EQUAL 0)
        message(FATAL_ERROR "${name}: ${output}${error}")
    elseif(NOT should_succeed AND result EQUAL 0)
        message(FATAL_ERROR "${name}: invalid guard band was accepted")
    endif()
endfunction()
check_guard(guard-16 "{\"render3d\":{\"width\":320,\"height\":240,\"guard_band\":16}}" 0 16 TRUE)
check_guard(guard-32 "{\"render3d\":{\"width\":320,\"height\":240,\"guard_band\":32}}" 0 32 TRUE)
check_guard(guard-absent-resets "{\"render3d\":{\"width\":320,\"height\":240}}" 16 0 TRUE)
check_guard(guard-odd "{\"render3d\":{\"width\":320,\"height\":240,\"guard_band\":8}}" 0 0 FALSE)
check_guard(guard-string "{\"render3d\":{\"width\":320,\"height\":240,\"guard_band\":\"16\"}}" 0 0 FALSE)
# render3d.output_scale: optional, 1, or 2 with a size whose double is a supported screen.
check_guard(scale-2 "{\"render3d\":{\"width\":320,\"height\":240,\"output_scale\":2}}" 0 0 TRUE -DEXPECTED_SCALE=2)
check_guard(scale-2-guard "{\"render3d\":{\"width\":320,\"height\":240,\"guard_band\":16,\"output_scale\":2}}" 0 16 TRUE
    -DEXPECTED_SCALE=2)
check_guard(scale-absent-resets "{\"render3d\":{\"width\":320,\"height\":240}}" 0 0 TRUE
    -DBLIT3D_OUTPUT_SCALE=2 -DEXPECTED_SCALE=1)
check_guard(scale-3 "{\"render3d\":{\"width\":320,\"height\":240,\"output_scale\":3}}" 0 0 FALSE)
check_guard(scale-string "{\"render3d\":{\"width\":320,\"height\":240,\"output_scale\":\"2\"}}" 0 0 FALSE)
check_profile(scale-2-too-large "{\"render3d\":{\"width\":480,\"height\":272,\"output_scale\":2}}" 160 120 480 272 FALSE)
# The 32blit and the web page have no 640x480 screen, so their builds of the same project ignore it.
check_guard(scale-ignored-on-32blit "{\"render3d\":{\"width\":320,\"height\":240,\"output_scale\":2}}" 0 0 TRUE
    -DCMAKE_SYSTEM_NAME=Generic -DEXPECTED_SCALE=1)
check_guard(scale-ignored-on-web "{\"render3d\":{\"width\":320,\"height\":240,\"output_scale\":2}}" 0 0 TRUE
    -DEMSCRIPTEN=1 -DEXPECTED_SCALE=1)
# A project's guard band does not stop its 32blit or web build: those targets have no render thread.
check_guard(guard-ignored-on-32blit "{\"render3d\":{\"width\":320,\"height\":240,\"guard_band\":16}}" 0 0 TRUE
    -DCMAKE_SYSTEM_NAME=Generic)
check_guard(guard-ignored-on-web "{\"render3d\":{\"width\":320,\"height\":240,\"guard_band\":16}}" 0 0 TRUE
    -DEMSCRIPTEN=1)
