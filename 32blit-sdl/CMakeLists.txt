add_library(BlitHalSDL STATIC
	DefaultMetadata.cpp
	File.cpp
	Input.cpp
	JPEG.cpp
	Main.cpp
	Multiplayer.cpp
	Renderer.cpp
	Audio.cpp
	System.cpp
	InputBindings.cpp
	../libs/world/input_names_sdl.cpp
)

if(NOT EMSCRIPTEN)
	target_sources(BlitHalSDL PRIVATE DefaultPanel.cpp)
endif()

if(NOT EMSCRIPTEN AND NOT ANDROID)
	if(BLIT_WORLD_TESTS)
		add_executable(blit_input_actions_tests ../libs/world/tests/input_actions_test.cpp ../libs/world/tests/input_bindings_test.cpp
			tests/framebuffer_pointer_test.cpp)
		target_link_libraries(blit_input_actions_tests PRIVATE BlitHalSDL GTest::gtest_main)
		add_test(NAME InputActions.SDLBindings COMMAND blit_input_actions_tests)
		# InputActions as device ports build it, reading binding files through blit::File.
		add_executable(blit_input_actions_none_tests ../libs/world/tests/input_actions_none_test.cpp ../libs/world/input_bindings_none.cpp)
		target_link_libraries(blit_input_actions_none_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME InputActions.NoPhysicalBindings COMMAND blit_input_actions_none_tests)
		add_executable(blit_frame_status_tests frame_status_test.cpp)
		target_link_libraries(blit_frame_status_tests PRIVATE GTest::gtest_main)
		add_test(NAME Simulator.FrameStatus COMMAND blit_frame_status_tests)

		add_executable(blit_fps_tests ../32blit/engine/fps_test.cpp)
		target_compile_definitions(blit_fps_tests PRIVATE BLIT_FPS_TEST_API)
		target_link_libraries(blit_fps_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.FrameRateCounter COMMAND blit_fps_tests)

		add_executable(blit_render_timing_tests ../32blit/engine/render_timing_test.cpp)
		target_link_libraries(blit_render_timing_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.RenderTiming COMMAND blit_render_timing_tests)

		add_executable(blit_frame_tests ../32blit/graphics/frame_test.cpp)
		target_link_libraries(blit_frame_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.DrawFrame COMMAND blit_frame_tests)

		add_executable(blit_map_tests ../32blit/types/map_test.cpp)
		target_link_libraries(blit_map_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.Map COMMAND blit_map_tests)

		add_executable(blit_interpolation_tests ../32blit/math/interpolation_test.cpp)
		target_link_libraries(blit_interpolation_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.Interpolation COMMAND blit_interpolation_tests)

		add_executable(blit_tweening_tests ../32blit/engine/tweening_test.cpp)
		target_link_libraries(blit_tweening_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.Tweening COMMAND blit_tweening_tests)

		add_executable(blit_profiler_tests ../32blit/engine/profiler_test.cpp)
		target_link_libraries(blit_profiler_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.Profiler COMMAND blit_profiler_tests)

		add_executable(blit_mode7_tests ../32blit/graphics/mode7_test.cpp)
		target_link_libraries(blit_mode7_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.Mode7 COMMAND blit_mode7_tests)

		add_executable(blit_custom_blend_tests ../32blit/graphics/custom_blend_test.cpp)
		target_link_libraries(blit_custom_blend_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.CustomBlend COMMAND blit_custom_blend_tests)

		add_executable(blit_audio_mix_tests ../32blit/audio/audio_mix_test.cpp)
		target_link_libraries(blit_audio_mix_tests PRIVATE BlitEngine GTest::gtest_main)
		add_test(NAME Engine.AudioMix COMMAND blit_audio_mix_tests)

		add_executable(blit_frame_rate_sdl_tests frame_rate_test.cpp)
		target_link_libraries(blit_frame_rate_sdl_tests PRIVATE BlitHalSDL GTest::gtest_main)
		add_test(NAME Simulator.FrameRateHUD COMMAND blit_frame_rate_sdl_tests)
		set_tests_properties(Simulator.FrameRateHUD PROPERTIES TIMEOUT 10)

		add_executable(blit_shoulder_buttons_tests tests/shoulder_buttons_test.cpp)
		target_link_libraries(blit_shoulder_buttons_tests PRIVATE BlitHalSDL GTest::gtest_main)
		add_test(NAME Simulator.ShoulderButtons COMMAND blit_shoulder_buttons_tests)

		# A release copy of the SDK may come without the examples.
		if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/../examples/cold-circuit/first_person_controls.hpp")
			add_executable(blit_first_person_controls_tests tests/first_person_controls_test.cpp)
			target_link_libraries(blit_first_person_controls_tests PRIVATE BlitHalSDL GTest::gtest_main)
			add_test(NAME Examples.FirstPersonControls COMMAND blit_first_person_controls_tests)
		endif()
	endif()
endif()

function (find_sdl_lib lib_name header_name)
	string(TOUPPER ${lib_name} VAR_PREFIX)

	# new enough SDL_image/_net have cmake config support
	find_package(${lib_name} QUIET)
	if(TARGET ${lib_name}::${lib_name})
		set(${VAR_PREFIX}_LIBRARY ${lib_name}::${lib_name} PARENT_SCOPE)
		set(${VAR_PREFIX}_INCLUDE_DIR "" PARENT_SCOPE)

		if(WIN32)
			get_property(LIB_DLL TARGET ${lib_name}::${lib_name} PROPERTY IMPORTED_LOCATION)
			set(${VAR_PREFIX}_DLL ${LIB_DLL} PARENT_SCOPE)
		endif()

		return()
	endif()

	message("find_package(${lib_name}) failed, trying manual search...")

	find_path(${VAR_PREFIX}_INCLUDE_DIR ${header_name}
		HINTS ${SDL2_DIR} ${SDL2_DIR}/../../../
		PATH_SUFFIXES SDL2 include/SDL2 include
	)

	find_library(${VAR_PREFIX}_LIBRARY
		NAMES ${lib_name}
		HINTS ${SDL2_DIR} ${SDL2_DIR}/../../../
		PATH_SUFFIXES lib
	)

	if(NOT ${VAR_PREFIX}_INCLUDE_DIR OR NOT ${VAR_PREFIX}_LIBRARY)
		message(FATAL_ERROR "${lib_name} not found!")
	endif()

endfunction()

if(EMSCRIPTEN)
	target_compile_options(BlitHalSDL
		PRIVATE -sUSE_SDL=2 -sUSE_SDL_IMAGE=2 -sUSE_SDL_NET=2
	)

	set(SDL2_LIBRARIES "-sUSE_SDL=2")
	set(SDL2_IMAGE_LIBRARY "-sUSE_SDL_IMAGE=2")
	set(SDL2_NET_LIBRARY "-sUSE_SDL_NET=2")

	set(EMSCRIPTEN_SHELL ${CMAKE_CURRENT_SOURCE_DIR}/emscripten-shell.html PARENT_SCOPE)
else()

	# fallback guess for SDL location on Windows
	if(MSVC AND NOT SDL2_DIR AND 32BLIT_DIR)
		set(SDL2_DIR "${32BLIT_DIR}/vs/sdl")
	endif()

	if(NOT TARGET SDL2::SDL2 AND NOT TARGET SDL2::SDL2-static)
		find_package(SDL2 REQUIRED)
	endif()

	if(SDL2_FRAMEWORK_PATH)
		set(SDL2_FRAMEWORK_PATH ${SDL2_FRAMEWORK_PATH} PARENT_SCOPE)
	endif()

	# If SDL2 was built using CMake, the generated configuration files define SDL2::* targets instead of the SDL2_* variables
	if(TARGET SDL2::SDL2)
		if(NOT TARGET SDL2::SDL2main)
			add_library(SDL2::SDL2main IMPORTED INTERFACE) # 2.24.0 is missing this target for macOS
		endif()

		set(SDL2_LIBRARIES SDL2::SDL2main SDL2::SDL2)
	# handle SDL2 built with only a static library
	elseif(TARGET SDL2::SDL2-static)
		set(SDL2_LIBRARIES SDL2::SDL2main SDL2::SDL2-static)
	else()
		target_include_directories(BlitHalSDL
			PUBLIC ${SDL2_INCLUDE_DIRS}
		)
	endif()

	# find SDL2_image
	find_sdl_lib(SDL2_image SDL_image.h)
	find_sdl_lib(SDL2_net SDL_net.h)

	target_include_directories(BlitHalSDL
		PUBLIC ${SDL2_IMAGE_INCLUDE_DIR} ${SDL2_NET_INCLUDE_DIR}
	)
endif()

target_link_libraries(BlitHalSDL PUBLIC BlitEngine ${SDL2_LIBRARIES} ${SDL2_IMAGE_LIBRARY} ${SDL2_NET_LIBRARY})

if(NOT EMSCRIPTEN)
	set(BLIT_MEMORY_CAP_MB 0 CACHE STRING "Simulator C++ heap cap in MiB (0 disables)")
	if(NOT BLIT_MEMORY_CAP_MB MATCHES "^(0|[1-9][0-9]*)$")
		message(FATAL_ERROR "BLIT_MEMORY_CAP_MB must be a nonnegative integer")
	endif()
	if(BLIT_MEMORY_CAP_MB GREATER 0)
		target_sources(BlitHalSDL PRIVATE MemoryBudget.cpp)
		target_compile_definitions(BlitHalSDL PRIVATE BLIT_MEMORY_CAP_MB=${BLIT_MEMORY_CAP_MB})
	endif()

	option(BLIT_DEV_BRIDGE "Enable the desktop development bridge in Debug builds" ON)
	option(BLIT_RELEASE_BRIDGE "Enable the localhost bridge in distributable editor preview builds" OFF)
	if(BLIT_DEV_BRIDGE)
		set(bridge_dir "${CMAKE_CURRENT_LIST_DIR}/../libs/bridge")
		set(bridge_enabled "$<OR:$<CONFIG:Debug>,$<BOOL:${BLIT_RELEASE_BRIDGE}>>")
		target_sources(BlitHalSDL PRIVATE "$<${bridge_enabled}:${bridge_dir}/bridge.cpp>")
		target_include_directories(BlitHalSDL PUBLIC "$<${bridge_enabled}:${bridge_dir}>")
		target_compile_definitions(BlitHalSDL PUBLIC "$<${bridge_enabled}:BLIT_DEV_BRIDGE=1>")
		target_link_libraries(BlitHalSDL PUBLIC "$<${bridge_enabled}:BlitWorld>")
		if(WIN32)
			target_link_libraries(BlitHalSDL PUBLIC "$<${bridge_enabled}:ws2_32>")
		endif()
	endif()
endif()

# copy SDL2 dlls to build/install dir for windows users
set(DLLS_TO_COPY)

if(SDL2_DLL)
	list(APPEND DLLS_TO_COPY ${SDL2_DLL})
endif()

if(SDL2_IMAGE_DLL)
	list(APPEND DLLS_TO_COPY ${SDL2_IMAGE_DLL})
endif()

if(SDL2_NET_DLL)
	list(APPEND DLLS_TO_COPY ${SDL2_NET_DLL})
endif()

foreach(TEST_TARGET blit_input_actions_tests blit_frame_rate_sdl_tests blit_shoulder_buttons_tests)
	if(TARGET ${TEST_TARGET})
		foreach(DLL IN LISTS DLLS_TO_COPY)
			add_custom_command(TARGET ${TEST_TARGET} POST_BUILD
				COMMAND ${CMAKE_COMMAND} -E copy_if_different
				"${DLL}" "$<TARGET_FILE_DIR:${TEST_TARGET}>"
				VERBATIM)
		endforeach()
	endif()
endforeach()

set(DLLS_TO_COPY ${DLLS_TO_COPY} PARENT_SCOPE)

# copy once for install
install(FILES ${DLLS_TO_COPY} DESTINATION bin)

if(DEFINED VIDEO_CAPTURE AND VIDEO_CAPTURE)
	find_path(AVCODEC_INCLUDE_DIR libavcodec/avcodec.h)
	find_library(AVCODEC_LIBRARY avcodec)

	find_path(AVFORMAT_INCLUDE_DIR libavformat/avformat.h)
	find_library(AVFORMAT_LIBRARY avformat)

	find_path(AVUTIL_INCLUDE_DIR libavutil/avutil.h)
	find_library(AVUTIL_LIBRARY avutil)

	find_library(SWRESAMPLE_LIBRARY swresample)

	find_library(SWSCALE_LIBRARY swscale)

	target_include_directories(BlitHalSDL PRIVATE ${AVCODEC_INCLUDE_DIR} ${AVFORMAT_INCLUDE_DIR} ${AVUTIL_INCLUDE_DIR})
	target_link_libraries(BlitHalSDL PUBLIC ${AVCODEC_LIBRARY} ${AVFORMAT_LIBRARY} ${AVUTIL_LIBRARY} ${SWRESAMPLE_LIBRARY} ${SWSCALE_LIBRARY})

	target_sources(BlitHalSDL PRIVATE VideoCapture.cpp VideoCaptureFfmpeg.cpp)

	target_compile_definitions(BlitHalSDL
		PRIVATE
			-DVIDEO_CAPTURE
			-D__STDC_CONSTANT_MACROS
	)
endif()

function(blit_executable NAME)
	message(STATUS "Processing ${NAME}")
	blit_executable_args(${ARGN})

	if(ANDROID)
		add_library(${NAME} SHARED ${SOURCES})
	else()
		add_executable(${NAME} MACOSX_BUNDLE ${SOURCES})
	endif()
	blit_licenses(${NAME})

	install(TARGETS ${NAME}
		LIBRARY DESTINATION lib
		RUNTIME DESTINATION bin
		BUNDLE DESTINATION bin
	)

	if (${CMAKE_CXX_COMPILER_ID} STREQUAL MSVC)
		target_link_libraries(${NAME} BlitHalSDL)
	elseif(${CMAKE_SYSTEM_NAME} STREQUAL Darwin)
  		target_link_libraries(${NAME} -Wl,-force_load BlitHalSDL)
	else()
  		target_link_libraries(${NAME} -Wl,--whole-archive BlitHalSDL -Wl,--no-whole-archive)
	endif()

	# copy dlls to build dir for dev, in one command because this runs after every link
	if(DLLS_TO_COPY)
		add_custom_command(TARGET ${NAME} POST_BUILD
			COMMAND ${CMAKE_COMMAND} -E copy_if_different
			${DLLS_TO_COPY}
			$<TARGET_FILE_DIR:${NAME}>
			VERBATIM
		)
	endif()

	if(EMSCRIPTEN)
		set_target_properties(${NAME} PROPERTIES
			SUFFIX ".html"
			LINK_FLAGS "-sENVIRONMENT=web -sSDL2_IMAGE_FORMATS=['jpg'] --shell-file ${EMSCRIPTEN_SHELL} -s'EXPORTED_RUNTIME_METHODS=[\"addRunDependency\", \"removeRunDependency\"]' -sTOTAL_STACK=1MB"
			LINK_DEPENDS ${EMSCRIPTEN_SHELL}
		)

		target_link_libraries(${NAME} "-lidbfs.js") # include the persistent IndexedDB-based filesystem

		install(FILES ${CMAKE_CURRENT_BINARY_DIR}/${NAME}.js ${CMAKE_CURRENT_BINARY_DIR}/${NAME}.wasm
			DESTINATION bin
		)
	endif()

	if(APPLE)
		set(SEARCH_DIRS /usr/local/lib /opt/homebrew/lib)

		# assuming all frameworks installed in the same place
		if(SDL2_FRAMEWORK_PATH)
			get_filename_component(FW_PARENT_DIR ${SDL2_FRAMEWORK_PATH} DIRECTORY)
			list(APPEND SEARCH_DIRS ${FW_PARENT_DIR})
		endif()

		file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/fixup.cmake
			CONTENT "
				include(BundleUtilities)
				fixup_bundle(\"\${CMAKE_INSTALL_PREFIX}/bin/$<TARGET_FILE_NAME:${NAME}>.app\" \"\" \"${SEARCH_DIRS}\")
			"
		)

		install(SCRIPT ${CMAKE_CURRENT_BINARY_DIR}/fixup.cmake)
	endif()
endfunction()

# Real games that print their emulated panel, without a display.
function(blit_panel_test NAME TARGET EXPECTED)
	add_test(NAME ${NAME} COMMAND ${TARGET} ${ARGN})
	set_tests_properties(${NAME} PROPERTIES TIMEOUT 30 PASS_REGULAR_EXPRESSION "panel ${EXPECTED}[\r\n]"
		ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIODRIVER=dummy;SDL_RENDER_DRIVER=software")
endfunction()
if(BLIT_WORLD_TESTS AND NOT EMSCRIPTEN AND NOT ANDROID)
	blit_executable(blit_panel_game tests/panel_game.cpp)
	blit_panel_test(Simulator.DefaultPanel blit_panel_game 320x240)
	blit_panel_test(Simulator.ChosenPanel blit_panel_game 480x272 --panel 480x272)
endif()

function(blit_metadata TARGET FILE)
	_blit_require_tools()
	if(NOT EXISTS ${FILE})
		set(FILE ${CMAKE_CURRENT_SOURCE_DIR}/${FILE})
	endif()

	# cause cmake to reconfigure whenever the asset list changes
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${FILE})

	# parse the metadata to variables
	execute_process(
		COMMAND ${32BLIT_TOOLS_EXECUTABLE} cmake --config ${FILE} --cmake ${CMAKE_CURRENT_BINARY_DIR}/metadata.cmake
		RESULT_VARIABLE TOOL_RESULT
	)
	if(${TOOL_RESULT})
		message(FATAL_ERROR "Reading metadata config failed!\n")
	endif()

	include(${CMAKE_CURRENT_BINARY_DIR}/metadata.cmake)

	if(APPLE)
		set_target_properties(${TARGET} PROPERTIES
			OUTPUT_NAME ${METADATA_TITLE}
			MACOSX_BUNDLE_BUNDLE_NAME ${METADATA_TITLE}
			MACOSX_BUNDLE_SHORT_VERSION_STRING ${METADATA_VERSION}
			MACOSX_BUNDLE_LONG_VERSION_STRING ${METADATA_VERSION}
			MACOSX_BUNDLE_COPYRIGHT "${METADATA_AUTHOR}"
			MACOSX_BUNDLE_ICON_FILE icon
		)

		set(ICON ${CMAKE_CURRENT_BINARY_DIR}/icon.icns)

		add_custom_command(
			OUTPUT ${ICON}
			COMMAND cd ${CMAKE_CURRENT_SOURCE_DIR} && ${32BLIT_TOOLS_EXECUTABLE} metadata --force --config ${FILE} --icns ${ICON}
			DEPENDS ${METADATA_DEPENDS} ${FILE}
			VERBATIM
		)

		target_sources(${TARGET} PRIVATE ${ICON})
		set_source_files_properties(${ICON} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
	endif()

	string(CONFIGURE "
const char *metadata_title = \"\${METADATA_TITLE}\";
const char *metadata_author = \"\${METADATA_AUTHOR}\";
const char *metadata_description = \"\${METADATA_DESCRIPTION}\";
const char *metadata_version = \"\${METADATA_VERSION}\";
const char *metadata_url = \"\${METADATA_URL}\";
const char *metadata_category = \"\${METADATA_CATEGORY}\";"
		METADATA_CONTENT ESCAPE_QUOTES
	)

	file(GENERATE OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_metadata.cpp CONTENT "${METADATA_CONTENT}")

	target_sources(${TARGET} PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_metadata.cpp)
endfunction()
