# The metadata executable links only the game's registration translation units.
# For a cross-build, export the manifest with a separate native build first.
function(blit_component_metadata TARGET OUTPUT)
	if(CMAKE_CROSSCOMPILING)
		message(FATAL_ERROR "blit_component_metadata requires a native build; pass its JSON to blit_tiled_assets for cross builds")
	endif()
	get_filename_component(output "${OUTPUT}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_BINARY_DIR}")
	get_filename_component(output_dir "${output}" DIRECTORY)
	add_executable(${TARGET}_export EXCLUDE_FROM_ALL "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/export_registry.cpp" ${ARGN})
	target_link_libraries(${TARGET}_export PRIVATE BlitWorld)
	# A game without 3D does not name the 3D components. The exporter still knows them, so that it can keep the ones a
	# registry already lists: the editor writes them for every new project, and its scenes may use them.
	if(NOT "${ARGN}" MATCHES "three_d_components\\.cpp|physics_3d_components\\.cpp")
		set(world "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../libs/world")
		target_sources(${TARGET}_export PRIVATE "${world}/three_d_components.cpp" "${world}/physics_3d_components.cpp")
		target_compile_definitions(${TARGET}_export PRIVATE BLIT_REGISTRY_KEEP_3D)
	endif()
	# SDK_INPUT_ACTIONS tables name blit::Button values (engine/input.hpp); the exporter needs only the header.
	target_include_directories(${TARGET}_export PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../../32blit")
	add_custom_command(OUTPUT "${output}"
		COMMAND ${CMAKE_COMMAND} -E make_directory "${output_dir}"
		COMMAND ${TARGET}_export "${output}.tmp" "${output}"
		COMMAND ${CMAKE_COMMAND} -E rename "${output}.tmp" "${output}"
		DEPENDS ${TARGET}_export VERBATIM)
	add_custom_target(${TARGET} DEPENDS "${output}")
	# It only runs when the exporter changes; see _blit_write_stage_script.
	set_target_properties(${TARGET} PROPERTIES BLIT_TRACKED_INPUTS TRUE)
endfunction()

function(blit_tiled_assets TARGET MAP SCHEMA REGISTRY)
	if(CMAKE_VERSION VERSION_LESS 3.21)
		message(FATAL_ERROR "blit_tiled_assets requires CMake 3.21+ for tileset dependency tracking")
	endif()
	find_package(Python 3.9 REQUIRED COMPONENTS Interpreter)
	cmake_parse_arguments(TILED "ACKNOWLEDGE_LOCAL_FONTS" "RASTERIZER" "" ${ARGN})
	if(TILED_UNPARSED_ARGUMENTS)
		message(FATAL_ERROR "Unknown blit_tiled_assets arguments: ${TILED_UNPARSED_ARGUMENTS}")
	endif()
	set(bake_args)
	if(TILED_RASTERIZER)
		list(APPEND bake_args --rasterizer "${TILED_RASTERIZER}")
	endif()
	if(TILED_ACKNOWLEDGE_LOCAL_FONTS)
		list(APPEND bake_args --acknowledge-local-fonts)
	endif()
	set(tools "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
	get_filename_component(schema "${SCHEMA}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
	get_filename_component(registry "${REGISTRY}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_BINARY_DIR}")
	get_target_property(previous_schema ${TARGET} BLIT_TILE_SCHEMA)
	if(previous_schema AND NOT previous_schema STREQUAL schema)
		message(FATAL_ERROR "All Tiled maps for ${TARGET} must share one tile flag schema")
	endif()
	if(NOT previous_schema)
		set_property(TARGET ${TARGET} PROPERTY BLIT_TILE_SCHEMA "${schema}")
		set(headers "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}_tiled")
		set(flags "${headers}/tile_flags.hpp")
		set(flags_stamp "${headers}/tile_flags.stamp")
		add_custom_command(OUTPUT "${flags_stamp}" "${flags}"
			COMMAND "${Python_EXECUTABLE}" -B "${tools}/blit_tools.py" tile-flags "${schema}" "${flags}"
			COMMAND ${CMAKE_COMMAND} -E touch "${flags_stamp}"
			DEPENDS "${schema}" "${tools}/blit_tools.py" "${tools}/blit_tiled.py" "${tools}/blit_tiled_reader.py" "${tools}/blit_tiled_native.py" "${tools}/blit_tiled_bake.py" "${tools}/blit_tiled_project.py" VERBATIM)
		add_custom_target(${TARGET}_tile_flags DEPENDS "${flags_stamp}" "${flags}")
		add_dependencies(${TARGET} ${TARGET}_tile_flags)
		target_include_directories(${TARGET} PRIVATE "${headers}")
	endif()
	string(SHA256 id "${MAP}")
	# Makefile depfile generators cannot faithfully round-trip all valid asset
	# names (notably semicolons). Ask the same converter for a bounded manifest
	# stat check each build; unchanged assets/headers keep their timestamps.
	add_custom_target(${TARGET}_tiled_${id}
		COMMAND "${Python_EXECUTABLE}" -B "${tools}/blit_tools.py" import "${MAP}"
			--project-dir "${CMAKE_CURRENT_SOURCE_DIR}" --schema "${schema}" --registry "${registry}"
			--if-changed ${bake_args}
		VERBATIM)
	add_dependencies(${TARGET} ${TARGET}_tiled_${id})
	# Staging is another dependency of the executable, so it must wait for the
	# import itself rather than race it during a parallel build.
	if(TARGET ${TARGET}_scene_data)
		add_dependencies(${TARGET}_scene_data ${TARGET}_tiled_${id})
	endif()
endfunction()
