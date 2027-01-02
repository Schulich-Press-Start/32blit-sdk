# Unit tests for sdk::world, built only with -DBLIT_WORLD_TESTS=ON.

include(FetchContent)
# Reuse the editor/runtime's pinned JSON dependency for descriptor tests only.
include(${CMAKE_CURRENT_LIST_DIR}/../../game_scene/AssetDependencies.cmake)

# GoogleTest, pinned to a release and checked against its hash.
# DOWNLOAD_EXTRACT_TIMESTAMP only exists in CMake 3.24+; older versions would pass it on as a bad argument.
set(extract_timestamp)
if(CMAKE_VERSION VERSION_GREATER_EQUAL "3.24")
	list(APPEND extract_timestamp DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
endif()
FetchContent_Declare(googletest
	URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
	URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
	${extract_timestamp}
)
# keep gtest out of `install` and the release zips
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
# not needed yet; turn on when a test needs mocks
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
# match the runtime library MSVC uses for the rest of the build
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest nlohmann_json)

add_executable(blit_world_tests
	actions_test.cpp
	collision_query_test.cpp
	collider_query_3d_test.cpp
	camera_rig_3d_test.cpp
	door_tracker_test.cpp
	grid_navigation_test.cpp
	grid_route_test.cpp
	grid_step_test.cpp
	native_map_geometry_test.cpp
	overlap_tracker_test.cpp
	physics_3d_components_test.cpp
	registry_export_test.cpp
	registry_test.cpp
	render_profile_test.cpp
	render_settings_test.cpp
	scene_test.cpp
	tile_movement_test.cpp
	terrain_tiles_test.cpp
	tile_props_test.cpp
	value_test.cpp
	world_test.cpp
	../physics_3d_components.cpp
	../../../32blit/types/map.cpp
)
target_link_libraries(blit_world_tests PRIVATE BlitWorld GTest::gtest_main nlohmann_json::nlohmann_json)

# The registry exporter as blit_component_metadata builds it, with test action declarations;
# registry_export_test.cpp runs it.
add_executable(blit_world_registry_export ../../../tools/blit-tools/export_registry.cpp registry_export_actions.cpp)
target_include_directories(blit_world_registry_export PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../../32blit")
target_link_libraries(blit_world_registry_export PRIVATE BlitWorld)
add_dependencies(blit_world_tests blit_world_registry_export)
target_compile_definitions(blit_world_tests PRIVATE "BLIT_REGISTRY_EXPORTER=\"$<TARGET_FILE:blit_world_registry_export>\"")
# The exporter of a game without 3D.
add_executable(blit_world_registry_export_2d ../../../tools/blit-tools/export_registry.cpp ../three_d_components.cpp ../physics_3d_components.cpp)
target_include_directories(blit_world_registry_export_2d PRIVATE "${CMAKE_CURRENT_LIST_DIR}/../../../32blit")
target_compile_definitions(blit_world_registry_export_2d PRIVATE BLIT_REGISTRY_KEEP_3D)
target_link_libraries(blit_world_registry_export_2d PRIVATE BlitWorld)
add_dependencies(blit_world_tests blit_world_registry_export_2d)
target_compile_definitions(blit_world_tests PRIVATE "BLIT_REGISTRY_EXPORTER_2D=\"$<TARGET_FILE:blit_world_registry_export_2d>\"")
if(WIN32)
	target_compile_definitions(blit_world_tests PRIVATE WIN32)
endif()

include(GoogleTest)
gtest_discover_tests(blit_world_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

# Per-step cost of the spatial-query work, priced on device rather than asserted. Not a GoogleTest
# case and EXCLUDE_FROM_ALL: a normal test run never spends time on it. It links only BlitWorld, so
# it needs no renderer, no display HAL and no asset.
add_executable(blit_spatial_query_bench EXCLUDE_FROM_ALL spatial_query_bench.cpp)
target_link_libraries(blit_spatial_query_bench PRIVATE BlitWorld)
set_target_properties(blit_spatial_query_bench PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS NO)
if(WIN32)
	target_compile_definitions(blit_spatial_query_bench PRIVATE WIN32)
endif()

# Its own program, not a GoogleTest case: it replaces global operator new and
# delete, which has to account for every allocation in the binary.
add_executable(blit_world_alloc_check no_allocation_check.cpp ../../../32blit/types/map.cpp)
target_link_libraries(blit_world_alloc_check PRIVATE BlitWorld nlohmann_json::nlohmann_json)
if(WIN32)
	target_compile_definitions(blit_world_alloc_check PRIVATE WIN32)
endif()
add_test(NAME NoAllocation.RuntimeWorldOperations COMMAND blit_world_alloc_check)

# Compile-only. Device toolchains (32blit.toolchain, pico-sdk) disable exceptions,
# so the world headers and sources must build without them. InputActions and its
# no-bindings backend are compiled into every device build of BlitEngine.
get_target_property(world_sources BlitWorld SOURCES)
list(TRANSFORM world_sources PREPEND "${CMAKE_CURRENT_LIST_DIR}/../")
add_library(blit_world_no_exceptions OBJECT no_exceptions_check.cpp ${world_sources}
	../input_actions.cpp ../input_bindings.cpp ../input_bindings_none.cpp)
target_include_directories(blit_world_no_exceptions PRIVATE "${CMAKE_CURRENT_LIST_DIR}/.."
	"${CMAKE_CURRENT_LIST_DIR}/../../../32blit")
target_compile_features(blit_world_no_exceptions PRIVATE cxx_std_17)
# The engine headers InputActions includes need it, as for the other test targets.
if(WIN32)
	target_compile_definitions(blit_world_no_exceptions PRIVATE WIN32)
endif()
if(MSVC)
	target_compile_options(blit_world_no_exceptions PRIVATE /EHs-c-)
	target_compile_definitions(blit_world_no_exceptions PRIVATE _HAS_EXCEPTIONS=0)
else()
	target_compile_options(blit_world_no_exceptions PRIVATE -fno-exceptions)
endif()
