# Optimizes the SDK libraries of the calling directory in MSVC Debug builds, and keeps their debug information.
#
# Unoptimized, one update of a 3D scene with a few moving bodies takes about as long as the 10 ms it simulates, so a
# Debug game falls behind and never catches up. Game code is built elsewhere and keeps its full Debug settings.
# /O2 is incompatible with /RTC, which CMake puts in the flags of a whole directory.
macro(blit_optimize_debug_libraries)
    if(MSVC OR CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        string(REGEX REPLACE "(/RTC[1csu]+|/Od|/Ob[0-3])( |$)" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
        string(APPEND CMAKE_CXX_FLAGS_DEBUG " /O2")
        # For a project whose CMake passes /RTC as a property instead.
        set(CMAKE_MSVC_RUNTIME_CHECKS "")
    endif()
endmacro()
