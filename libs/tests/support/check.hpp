// CHECK for the SDK test programs that cannot use GoogleTest because they
// count every heap allocation in the process (see allocation_guard.hpp).
// A failed check prints file:line and the expression, then exits non-zero.
#pragma once

#include <cstdio>
#include <cstdlib>

namespace test_support {
  /// @brief Report a failed CHECK and end the test program.
  /// @param file Source file of the check.
  /// @param line Line of the check.
  /// @param expression The expression that was false.
  [[noreturn]] inline void fail(const char *file, int line, const char *expression) {
    std::fprintf(stderr, "%s:%d: assertion failed: %s\n", file, line, expression);
    std::exit(EXIT_FAILURE);
  }
}

#define CHECK(expression) do { if(!(expression)) test_support::fail(__FILE__, __LINE__, #expression); } while(false)
