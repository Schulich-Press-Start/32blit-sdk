#include "engine/api_private.hpp"

#include <chrono>
#include <cstdio>
#include <limits>

namespace {
uint64_t elapsed_microseconds() {
    static const auto epoch = std::chrono::steady_clock::now();
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - epoch).count());
}
uint32_t milliseconds() { return static_cast<uint32_t>(elapsed_microseconds() / 1000); }
uint32_t microseconds() { return static_cast<uint32_t>(elapsed_microseconds()); }
uint32_t maximum_timer() { return std::numeric_limits<uint32_t>::max(); }
uint32_t random_value() {
    static uint32_t state = 0x32b117u;
    state = state * 1664525u + 1013904223u;
    return state;
}
void debug_line(const char* text) { std::fprintf(stderr, "%s\n", text); }

blit::APIConst make_api() {
    blit::APIConst result{};
    result.version_major = blit::api_version_major;
    result.version_minor = blit::api_version_minor;
    result.now = milliseconds;
    result.random = random_value;
    result.debug = debug_line;
    result.get_us_timer = microseconds;
    result.get_max_us_timer = maximum_timer;
    // Only caller-owned Surfaces are used. Unavailable display, file and input
    // services stay null; there is no HAL and no replacement Renderer3D.
    return result;
}
const blit::APIConst graphics_api = make_api();
// Static zero-initialization plus normal explicit member constructors.
blit::APIData input_data;
}

namespace blit {
const APIConst& api = graphics_api;
APIData& api_data = input_data;
}
