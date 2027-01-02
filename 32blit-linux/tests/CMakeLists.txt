# Unit tests for 32blit-linux.
#
# Built only when configured with -DBLIT_LINUX_TESTS=ON (see 32blit-config.cmake).
#
#   cmake -S . -B build -D32BLIT_LINUX=ON -DBLIT_LINUX_TESTS=ON
#   cmake --build build
#   ctest --test-dir build --output-on-failure
#
# With -DCMAKE_TOOLCHAIN_FILE=t113.toolchain instead of -D32BLIT_LINUX=ON, the
# tests build as ARM code and ctest runs them through qemu-arm.

include(FetchContent)

# GoogleTest, pinned to a release and checked against its hash.
FetchContent_Declare(googletest
	URL https://github.com/google/googletest/archive/refs/tags/v1.17.0.tar.gz
	URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
	DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
# keep gtest out of `install` and the release zips
set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
# not needed yet; turn on when a test needs mocks
set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

# One test executable for the whole port.
# Tests compile the port's .cpp files they need directly, instead of linking
# BlitHalLinux, because that library contains the game's main().
add_executable(blit_linux_tests
	drm_select_test.cpp
	file_test.cpp
	input_evdev_test.cpp
	panel_test.cpp
	screen_fit_test.cpp
	../file.cpp
	../panel.cpp
)
target_include_directories(blit_linux_tests PRIVATE ..)
target_link_libraries(blit_linux_tests PRIVATE BlitEngine GTest::gtest_main)

# Register every TEST() with CTest as its own test.
# PRE_TEST lists the tests when ctest runs, not during the build, so the build
# stays fast and still works when cross-compiling. NO_PRETTY_VALUES keeps the
# readable names from the tests' name generators (e.g. RGB565_to_RGB666).
include(GoogleTest)
gtest_discover_tests(blit_linux_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

# InputActions as every non-SDL port builds it: fallback rows from binding files, no key bindings.
add_executable(blit_linux_input_actions_tests ../../libs/world/tests/input_actions_none_test.cpp)
target_link_libraries(blit_linux_input_actions_tests PRIVATE BlitEngine GTest::gtest_main)
# BlitEngine carries the no-bindings source only in real port builds; a host test build adds it here.
if(NOT (32BLIT_HW OR 32BLIT_LINUX OR PICO_SDK_PATH))
  target_sources(blit_linux_input_actions_tests PRIVATE ../../libs/world/input_bindings_none.cpp)
endif()
gtest_discover_tests(blit_linux_input_actions_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

# Exercise real wait-selection code without opening a display or sleeping.
add_executable(blit_framebuffer_wait_tests framebuffer_wait_test.cpp ../framebuffer_wait.cpp)
target_include_directories(blit_framebuffer_wait_tests PRIVATE ..)
target_link_libraries(blit_framebuffer_wait_tests PRIVATE GTest::gtest_main)
target_compile_features(blit_framebuffer_wait_tests PRIVATE cxx_std_17)
target_link_options(blit_framebuffer_wait_tests PRIVATE
	"LINKER:--wrap=ioctl" "LINKER:--wrap=nanosleep"
	"LINKER:--wrap=clock_gettime" "LINKER:--wrap=clock_getres")
gtest_discover_tests(blit_framebuffer_wait_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(blit_fps_tests ../../32blit/engine/fps_test.cpp)
target_compile_definitions(blit_fps_tests PRIVATE BLIT_FPS_TEST_API)
target_link_libraries(blit_fps_tests PRIVATE BlitEngine GTest::gtest_main)
gtest_discover_tests(blit_fps_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(blit_render_timing_tests ../../32blit/engine/render_timing_test.cpp)
target_link_libraries(blit_render_timing_tests PRIVATE BlitEngine GTest::gtest_main)
gtest_discover_tests(blit_render_timing_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(blit_audio_mix_tests ../../32blit/audio/audio_mix_test.cpp)
target_link_libraries(blit_audio_mix_tests PRIVATE BlitEngine GTest::gtest_main)
gtest_discover_tests(blit_audio_mix_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(blit_tweening_tests ../../32blit/engine/tweening_test.cpp)
target_link_libraries(blit_tweening_tests PRIVATE BlitEngine GTest::gtest_main)
gtest_discover_tests(blit_tweening_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(blit_profiler_tests ../../32blit/engine/profiler_test.cpp)
target_link_libraries(blit_profiler_tests PRIVATE BlitEngine GTest::gtest_main)
gtest_discover_tests(blit_profiler_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(blit_mode7_tests ../../32blit/graphics/mode7_test.cpp)
target_link_libraries(blit_mode7_tests PRIVATE BlitEngine GTest::gtest_main)
gtest_discover_tests(blit_mode7_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)

add_executable(blit_custom_blend_tests ../../32blit/graphics/custom_blend_test.cpp)
target_link_libraries(blit_custom_blend_tests PRIVATE BlitEngine GTest::gtest_main)
gtest_discover_tests(blit_custom_blend_tests DISCOVERY_MODE PRE_TEST NO_PRETTY_VALUES)
