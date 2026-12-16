// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <semaphore>
#include <thread>
#include <vector>

namespace wenyi::software {
namespace {

// Persistent helper threads for tile rendering. Creating a fresh thread per
// tile worker on every frame dominated resize and near-full repaint latency;
// the pool is created lazily and joins on process shutdown.
//
// Each helper blocks on its own semaphore instead of broadcasting a shared
// condition variable. The render thread writes the task fields before releasing
// the participating workers, so every worker observes the task through the
// semaphore acquire; completion is an atomic countdown with a single
// semaphore release for the render thread. This avoids the mutex-handoff chain
// of notify_all on every frame, especially for small partial-damage batches.
class TileWorkerPool {
 public:
  static TileWorkerPool& Instance() {
    static TileWorkerPool pool;
    return pool;
  }

  void Run(size_t workers, void (*function)(void*), void* context) {
    if (workers <= 1) {
      function(context);
      return;
    }
    std::lock_guard<std::mutex> run_lock(run_mutex_);
    const size_t needed = workers - 1;
    while (threads_.size() < needed) {
      auto wake = std::make_unique<std::counting_semaphore<1>>(0);
      std::counting_semaphore<1>* wake_ptr = wake.get();
      wake_semaphores_.push_back(std::move(wake));
      threads_.emplace_back([this, wake_ptr]() { WorkerMain(wake_ptr); });
    }
    task_function_ = function;
    task_context_ = context;
    remaining_.store(needed, std::memory_order_relaxed);
    for (size_t index = 0; index < needed; ++index) {
      wake_semaphores_[index]->release();
    }
    function(context);
    done_.acquire();
  }

 private:
  TileWorkerPool() = default;
  ~TileWorkerPool() {
    stopping_.store(true, std::memory_order_release);
    for (std::unique_ptr<std::counting_semaphore<1>>& wake : wake_semaphores_) {
      wake->release();
    }
    for (std::thread& thread : threads_) {
      if (thread.joinable()) {
        thread.join();
      }
    }
  }

  void WorkerMain(std::counting_semaphore<1>* wake) {
    SoftwareScratch scratch;
    SoftwareScratchScope scratch_scope(&scratch);
    while (true) {
      wake->acquire();
      if (stopping_.load(std::memory_order_acquire)) {
        return;
      }
      void (*function)(void*) = task_function_;
      void* context = task_context_;
      try {
        function(context);
      } catch (...) {
      }
      if (remaining_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        done_.release();
      }
    }
  }

  std::mutex run_mutex_;
  std::vector<std::thread> threads_;
  std::vector<std::unique_ptr<std::counting_semaphore<1>>> wake_semaphores_;
  std::binary_semaphore done_{0};
  std::atomic<size_t> remaining_{0};
  std::atomic<bool> stopping_{false};
  void (*task_function_)(void*) = nullptr;
  void* task_context_ = nullptr;
};

struct TileJobDispatch {
  wy_context* ctx = nullptr;
  const FrameSnapshot* frame = nullptr;
  int margin = 0;
  const std::vector<CommandInfo>* infos = nullptr;
  Image* out = nullptr;
  SoftwareTextCache* text_cache = nullptr;
  std::vector<TileJob>* jobs = nullptr;
  bool first_command_opaque_cover = false;
  std::atomic<size_t> next{0};
};

void ExecuteTileJobs(void* raw_dispatch) {
  TileJobDispatch& dispatch = *static_cast<TileJobDispatch*>(raw_dispatch);
  const size_t count = dispatch.jobs->size();
  while (true) {
    const size_t index = dispatch.next.fetch_add(1, std::memory_order_relaxed);
    if (index >= count) {
      return;
    }
    TileJob& job = (*dispatch.jobs)[index];
    try {
      RenderTileJob(dispatch.ctx, *dispatch.frame, *job.tile, dispatch.margin, *dispatch.infos,
                    dispatch.out, &job.pixels, dispatch.text_cache,
                    dispatch.first_command_opaque_cover, job.command_indices, job.command_count);
    } catch (...) {
      job.pixels.clear();
    }
  }
}

}  // namespace

void RunSoftwareTileJobs(size_t workers, wy_context* ctx, const FrameSnapshot& frame, int margin,
                         const std::vector<CommandInfo>& infos, Image* out,
                         SoftwareTextCache* text_cache, bool first_command_opaque_cover,
                         std::vector<TileJob>* jobs) {
  SoftwareScratch fallback_scratch;
  std::optional<SoftwareScratchScope> fallback_scope;
  if (CurrentSoftwareScratch() == nullptr) {
    fallback_scope.emplace(&fallback_scratch);
  }
  TileJobDispatch dispatch;
  dispatch.ctx = ctx;
  dispatch.frame = &frame;
  dispatch.margin = margin;
  dispatch.infos = &infos;
  dispatch.out = out;
  dispatch.text_cache = text_cache;
  dispatch.jobs = jobs;
  dispatch.first_command_opaque_cover = first_command_opaque_cover;
  TileWorkerPool::Instance().Run(workers, &ExecuteTileJobs, &dispatch);
}

}  // namespace wenyi::software
