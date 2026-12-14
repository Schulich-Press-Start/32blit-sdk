#pragma once
// Private to BlitScene3D. BLIT_SCENE_THREADS is set by Scene3D.cmake where the platform has threads
// and the standard library provides std::mutex and std::thread (MinGW win32 thread model does not);
// without it the mutex is empty and Reprojection3D stays Off.

#if defined(BLIT_SCENE_THREADS) && BLIT_SCENE_THREADS
#define BLIT_SCENE_HAS_THREADS 1
#include <mutex>
#else
#define BLIT_SCENE_HAS_THREADS 0
#endif

namespace sdk {
  namespace thread_detail {
#if BLIT_SCENE_HAS_THREADS
    constexpr bool available = true;
    using Mutex = std::mutex;
    using Lock = std::lock_guard<std::mutex>;
#else
    constexpr bool available = false;
    /// @brief Nothing to lock without threads.
    struct Mutex {};
    /// @brief Locks nothing.
    struct Lock {
      /// @brief Takes the mutex for symmetry with std::lock_guard.
      explicit Lock(Mutex &) noexcept {}
    };
#endif
  }
}
