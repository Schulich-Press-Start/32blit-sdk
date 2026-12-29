#pragma once

// Forced into the two private C++20 implementation targets only. Pip3D's
// desktop simulator macro selects a different PipCore runtime, not this port.
#if defined(ESP_PLATFORM) || defined(ESP32) || defined(ARDUINO_ARCH_ESP32) || defined(PIP3D_PC)
#error "Blit3D supports only Pip3D's non-ESP32, non-simulator platform path"
#endif
#if defined(PIP3D_SIMD) && PIP3D_SIMD
#error "Blit3D does not support the Xtensa SIMD profile"
#endif

#if defined(_MSC_VER)
#include <bit>
namespace blit3d_compiler {
inline int count_leading_zeroes(unsigned int value) noexcept {
    return std::countl_zero(value);
}
}
#ifndef __builtin_clz
#define __builtin_clz(value) ::blit3d_compiler::count_leading_zeroes(value)
#endif
#elif defined(__GNUC__) || defined(__clang__)
#ifndef alloca
#define alloca(bytes) __builtin_alloca(bytes)
#endif
#else
#error "Blit3D requires MSVC, GCC, or Clang"
#endif
