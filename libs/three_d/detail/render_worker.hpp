#pragma once
#include <cassert>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <system_error>
#include <thread>
#ifdef __linux__
#include <pthread.h>
#include <sched.h>
#endif

namespace sdk::render_detail {
// Band zero stays with the owner: it starts each renderer's frame epoch.
// The two existing lanes claim the remaining disjoint bands without a barrier. The bands that took
// longest in the last frame go first: a long band claimed last leaves the other lane waiting.
class BandWork {
public:
  static constexpr int most_bands = 32;

  // Call while no lane is drawing.
  void reset(int count) noexcept {
    assert(count > 0 && count <= most_bands);
    if(count - 1 != claimable_) {
      claimable_ = count - 1;
      for(int i = 0; i < claimable_; ++i) order_[i] = uint8_t(claimable_ - i);
      cost_.fill(0);
    }
    for(int i = 1; i < claimable_; ++i) {
      const uint8_t band = order_[i];
      int place = i;
      for(; place > 0 && cost_[order_[place - 1]] < cost_[band]; --place) order_[place] = order_[place - 1];
      order_[place] = band;
    }
    next_.store(0, std::memory_order_relaxed);
  }
  // The next band to draw, or 0 when none is left.
  int take() noexcept {
    const int i = next_.fetch_add(1, std::memory_order_relaxed);
    return i < claimable_ ? order_[i] : 0;
  }
  // Only the lane that claimed the band may record its time, in any unit, before the frame ends.
  void record(int band, uint32_t cost) noexcept { cost_[band] = cost; }

private:
  std::array<uint32_t, most_bands> cost_{};
  std::array<uint8_t, most_bands> order_{};
  int claimable_ = 0;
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
