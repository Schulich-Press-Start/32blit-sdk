#pragma once
#include <cassert>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <system_error>
#include <thread>
#ifdef __linux__
#include <pthread.h>
#include <sched.h>
#endif

namespace sdk::render_detail {
// Band zero stays with the owner: it starts each renderer's frame epoch.
// The two existing lanes claim the remaining disjoint bands without a barrier.
class BandWork {
public:
  void reset(int count) noexcept { next_.store(count - 1, std::memory_order_relaxed); }
  int take() noexcept { return next_.fetch_sub(1, std::memory_order_relaxed); }
private:
  std::atomic<int> next_{0};
};

// One outstanding task, owned by the rendering thread. Tasks must not throw.
// wait() publishes all task writes; stop() drains work before joining.
class RenderWorker {
public:
  using Task = void (*)(void*);
  RenderWorker() = default;
  RenderWorker(const RenderWorker&) = delete;
  RenderWorker& operator=(const RenderWorker&) = delete;
  ~RenderWorker() { stop(); }

  bool start(int cpu = -1) {
    assert(!thread_.joinable());
    if(cpu < -1) return false;
#ifdef __linux__
    if(cpu >= CPU_SETSIZE) return false;
#else
    if(cpu >= 0) return false;
#endif
    stopping_ = false;
    try {
      thread_ = std::thread(&RenderWorker::run, this);
    } catch (const std::system_error&) {
      return false;
    }
#ifdef __linux__
    // Reprojection3D finds the lanes by this name to apply its render_nice to them alone.
    pthread_setname_np(thread_.native_handle(), "blit3d-lane");
    if(cpu >= 0) {
      cpu_set_t affinity;
      CPU_ZERO(&affinity);
      CPU_SET(cpu, &affinity);
      // Apply once before callers can submit work; never change the owner thread.
      if(pthread_setaffinity_np(thread_.native_handle(), sizeof(affinity), &affinity) != 0) {
        stop();
        return false;
      }
    }
#endif
    return true;
  }

  void submit(Task task, void* context) {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      assert(thread_.joinable() && task && !pending_ && !busy_);
      task_ = task;
      context_ = context;
      pending_ = true;
    }
    ready_.notify_one();
  }

  void wait() {
    std::unique_lock<std::mutex> lock(mutex_);
    done_.wait(lock, [this] { return !pending_ && !busy_; });
  }

  void stop() {
    if (!thread_.joinable()) return;
    wait();
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    ready_.notify_one();
    thread_.join();
  }

private:
  void run() {
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
      ready_.wait(lock, [this] { return stopping_ || pending_; });
      if (stopping_) return;
      const Task task = task_;
      void* context = context_;
      pending_ = false;
      busy_ = true;
      lock.unlock();
      task(context);
      lock.lock();
      busy_ = false;
      done_.notify_one();
    }
  }

  std::thread thread_;
  std::mutex mutex_;
  std::condition_variable ready_, done_;
  Task task_ = nullptr;
  void* context_ = nullptr;
  bool pending_ = false, busy_ = false, stopping_ = false;
};
}
