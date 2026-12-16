// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "render/software/software_internal.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

namespace wenyi::software {
namespace {

// Persistent helper threads for tile rendering. Creating a fresh thread per
// tile worker on every frame dominated resize and near-full repaint latency;
// the pool is created lazily and joins on process shutdown.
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
    std::unique_lock<std::mutex> lock(mutex_);
    const size_t needed = workers - 1;
    while (threads_.size() < needed) {
      const size_t index = threads_.size();
      threads_.emplace_back([this, index]() { WorkerMain(index); });
    }
    task_function_ = function;
    task_context_ = context;
    participants_ = needed;
    remaining_ = needed;
    ++generation_;
    lock.unlock();
    wake_.notify_all();
    function(context);
    lock.lock();
    done_.wait(lock, [this]() { return remaining_ == 0; });
  }

 private:
  TileWorkerPool() = default;
  ~TileWorkerPool() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
      ++generation_;
    }
    wake_.notify_all();
    for (std::thread& thread : threads_) {
      if (thread.joinable()) {
        thread.join();
      }
    }
  }

  void WorkerMain(size_t index) {
    SoftwareScratch scratch;
    SoftwareScratchScope scratch_scope(&scratch);
    uint64_t seen_generation = 0;
    while (true) {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock,
                 [this, seen_generation]() { return stopping_ || generation_ != seen_generation; });
      if (stopping_) {
        return;
      }
      seen_generation = generation_;
      const size_t participants = participants_;
      void (*function)(void*) = task_function_;
      void* context = task_context_;
      lock.unlock();
      if (index < participants) {
        try {
          function(context);
        } catch (...) {
        }
        lock.lock();
        if (--remaining_ == 0) {
          done_.notify_one();
        }
      }
    }
  }

  std::mutex run_mutex_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::condition_variable done_;
  std::vector<std::thread> threads_;
  void (*task_function_)(void*) = nullptr;
  void* task_context_ = nullptr;
  size_t participants_ = 0;
  size_t remaining_ = 0;
  uint64_t generation_ = 0;
  bool stopping_ = false;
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
                    dispatch.first_command_opaque_cover);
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
