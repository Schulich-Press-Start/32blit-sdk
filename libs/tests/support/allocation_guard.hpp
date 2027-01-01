// Heap-allocation counter shared by the SDK's no-allocation tests.
//
// Including this header replaces every global operator new and delete,
// aligned and nothrow forms included, so all of a program's allocations go
// through one matching pair (a partial set shows up under AddressSanitizer as
// alloc-dealloc-mismatch). Include it from exactly one source file per
// executable: the replacements are ordinary definitions.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>

namespace test_support {
  /// @brief Allocations made through operator new while `counting_allocations` is true.
  /// Tests compare it before and after the calls under test; the absolute value is meaningless.
  // Volatile because compilers may assume operator new changes no global, and then read this too early.
  inline volatile size_t allocations = 0;
  /// @brief Lets a test exclude its harness (for example GoogleTest) from the count.
  inline bool counting_allocations = true;

  /// @brief Counted malloc that never returns null for a zero-byte request.
  /// @param size Bytes requested.
  /// @return The block, or null when the system is out of memory.
  inline void *counted_malloc(size_t size) noexcept {
    if(counting_allocations) allocations = allocations + 1;
    return std::malloc(size ? size : 1);
  }

  /// @brief Counted over-aligned allocation; the original malloc pointer is stored just below the result.
  /// @param size Bytes requested.
  /// @param alignment Power-of-two alignment in bytes.
  /// @return The aligned block, or null when the system is out of memory.
  inline void *counted_aligned(size_t size, size_t alignment) noexcept {
    void *base = counted_malloc(size + alignment + sizeof(void *));
    if(!base) return nullptr;
    const uintptr_t address = (reinterpret_cast<uintptr_t>(base) + sizeof(void *) + alignment - 1) & ~(uintptr_t(alignment) - 1);
    void *block = reinterpret_cast<void *>(address);
    static_cast<void **>(block)[-1] = base;
    return block;
  }

  /// @brief Releases a block from counted_aligned.
  /// @param block The aligned block, or null.
  inline void free_aligned(void *block) noexcept {
    if(block) std::free(static_cast<void **>(block)[-1]);
  }

  /// @brief Throwing form used by the non-nothrow operators.
  /// @param block Result of an allocation attempt.
  /// @return block when it is not null.
  inline void *or_throw(void *block) {
    if(!block) throw std::bad_alloc();
    return block;
  }
}

void *operator new(size_t size) { return test_support::or_throw(test_support::counted_malloc(size)); }
void *operator new[](size_t size) { return test_support::or_throw(test_support::counted_malloc(size)); }
void *operator new(size_t size, const std::nothrow_t &) noexcept { return test_support::counted_malloc(size); }
void *operator new[](size_t size, const std::nothrow_t &) noexcept { return test_support::counted_malloc(size); }
void operator delete(void *block) noexcept { std::free(block); }
void operator delete[](void *block) noexcept { std::free(block); }
void operator delete(void *block, size_t) noexcept { std::free(block); }
void operator delete[](void *block, size_t) noexcept { std::free(block); }
void operator delete(void *block, const std::nothrow_t &) noexcept { std::free(block); }
void operator delete[](void *block, const std::nothrow_t &) noexcept { std::free(block); }

void *operator new(size_t size, std::align_val_t alignment) {
  return test_support::or_throw(test_support::counted_aligned(size, size_t(alignment)));
}
void *operator new[](size_t size, std::align_val_t alignment) {
  return test_support::or_throw(test_support::counted_aligned(size, size_t(alignment)));
}
void *operator new(size_t size, std::align_val_t alignment, const std::nothrow_t &) noexcept {
  return test_support::counted_aligned(size, size_t(alignment));
}
void *operator new[](size_t size, std::align_val_t alignment, const std::nothrow_t &) noexcept {
  return test_support::counted_aligned(size, size_t(alignment));
}
void operator delete(void *block, std::align_val_t) noexcept { test_support::free_aligned(block); }
void operator delete[](void *block, std::align_val_t) noexcept { test_support::free_aligned(block); }
void operator delete(void *block, size_t, std::align_val_t) noexcept { test_support::free_aligned(block); }
void operator delete[](void *block, size_t, std::align_val_t) noexcept { test_support::free_aligned(block); }
void operator delete(void *block, std::align_val_t, const std::nothrow_t &) noexcept { test_support::free_aligned(block); }
void operator delete[](void *block, std::align_val_t, const std::nothrow_t &) noexcept { test_support::free_aligned(block); }
