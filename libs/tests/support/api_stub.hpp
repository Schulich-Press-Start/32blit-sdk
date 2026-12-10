// Engine API table for SDK tests that run without a HAL.
//
// The engine reaches the port through blit::api and blit::api_data, which a
// real port defines. A test executable defines them once with
// BLIT_TEST_API(table), usually with make_api() or a copy it adjusts.
// Services a test does not set stay null, so calling one fails loudly.
#pragma once

#include "engine/api_private.hpp"

#include <cstdint>
#include <cstdio>

namespace test_support {
  /// @brief Milliseconds returned by blit::now() in make_api() tables; tests advance it by hand.
  inline uint32_t clock_ms = 1000;

  /// @brief Input and display state the engine writes through blit::api_data.
  inline blit::APIData api_data;

  /// @brief An API table with a manual clock, a fixed random sequence and debug output on stderr.
  /// The microsecond timer follows clock_ms, so timing code sees the same time as blit::now().
  /// @return The table; set any further services (channels, save path) on the copy.
  inline blit::APIConst make_api() {
    blit::APIConst api{};
    api.version_major = blit::api_version_major;
    api.version_minor = blit::api_version_minor;
    api.now = [] { return clock_ms; };
    api.random = [] {
      // Numerical Recipes LCG: deterministic, so tests that draw random values repeat exactly.
      static uint32_t state = 0x32b117u;
      state = state * 1664525u + 1013904223u;
      return state;
    };
    api.get_us_timer = [] { return clock_ms * 1000u; };
    api.get_max_us_timer = [] { return UINT32_MAX; };
    api.debug = [](const char *text) { std::fprintf(stderr, "%s\n", text); };
    return api;
  }
}

/// Define blit::api as `table` (an lvalue with static storage) and blit::api_data.
/// Use once per test executable, at namespace scope.
#define BLIT_TEST_API(table) \
  namespace blit { const APIConst &api = (table); APIData &api_data = test_support::api_data; }
