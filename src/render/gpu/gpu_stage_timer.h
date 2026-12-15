// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

#include "core/internal.h"

namespace wenyi::gpu {

// Measures the GPU backend's CPU stages without folding the blocking display
// acquire into encode. A failed/early-return frame still publishes its measured
// stages; cumulative present totals only advance after MarkPresented().
// SDL3 GPU exposes no command-buffer timestamp query, so this path never sets
// WY_TIMING_CAP_GPU_TIMESTAMP or gpu_timing_valid and never fabricates gpu_us.
class StageTimer {
 public:
  StageTimer(wy_context* ctx, bool presenting)
      : ctx_(ctx), presenting_(presenting), mark_(Clock::now()) {}

  ~StageTimer() { Finish(); }

  void WaitBegin() {
    FlushEncode();
    wait_measured_ = true;
    wait_begin_ = Clock::now();
  }
  void WaitEnd() {
    const Clock::time_point now = Clock::now();
    wait_ += now - wait_begin_;
    mark_ = now;
  }
  void SubmitBegin() {
    FlushEncode();
    // Encoding ends at submit. Post-submit bookkeeping is not an encode stage.
    encode_closed_ = true;
    submit_measured_ = true;
    submit_begin_ = Clock::now();
  }
  void SubmitEnd() {
    const Clock::time_point now = Clock::now();
    submit_ += now - submit_begin_;
    mark_ = now;
  }
  void CommandAcquireBegin() {
    FlushEncode();
    // Command-buffer acquisition is device backpressure, not encode. It gets
    // its own stage so a present-queue stall is not misreported as encode.
    command_acquire_begin_ = Clock::now();
  }
  void CommandAcquireEnd() {
    const Clock::time_point now = Clock::now();
    command_acquire_ += now - command_acquire_begin_;
    mark_ = now;
  }
  void GpuWaitBegin() {
    FlushEncode();
    gpu_wait_measured_ = true;
    gpu_wait_begin_ = Clock::now();
  }
  void GpuWaitEnd() {
    const Clock::time_point now = Clock::now();
    gpu_wait_ += now - gpu_wait_begin_;
    mark_ = now;
  }
  void MarkPresented() { presented_ = true; }

 private:
  using Clock = std::chrono::steady_clock;

  void FlushEncode() {
    const Clock::time_point now = Clock::now();
    if (!encode_closed_) {
      encode_ += now - mark_;
    }
    mark_ = now;
  }

  void Finish() {
    if (finished_) {
      return;
    }
    finished_ = true;
    FlushEncode();
    const uint32_t encode_us = TimingMicros(encode_);
    const uint32_t submit_us = TimingMicros(submit_);
    const uint32_t wait_us = TimingMicros(wait_);
    const uint32_t gpu_wait_us = TimingMicros(gpu_wait_);
    const uint32_t command_acquire_us = TimingMicros(command_acquire_);
    ctx_->stats.raster_us = 0;
    ctx_->stats.encode_us = encode_us;
    ctx_->stats.submit_us = submit_us;
    ctx_->stats.present_wait_us = presenting_ ? wait_us : 0;
    ctx_->stats.gpu_wait_us = presenting_ ? 0 : gpu_wait_us;
    ctx_->stats.gpu_us = 0;
    ctx_->stats.gpu_timing_valid = 0;
    ctx_->stats.command_acquire_us = command_acquire_us;
    ctx_->stats.timing_capabilities |= WY_TIMING_CAP_CPU_ENCODE;
    if (submit_measured_) {
      ctx_->stats.timing_capabilities |= WY_TIMING_CAP_CPU_SUBMIT;
    }
    if (presenting_ && wait_measured_) {
      ctx_->stats.timing_capabilities |= WY_TIMING_CAP_PRESENT_WAIT;
    }
    if (gpu_wait_measured_) {
      ctx_->stats.timing_capabilities |= WY_TIMING_CAP_GPU_WAIT;
    }
    if (presenting_ && presented_) {
      ctx_->present_stats.present_encode_us += encode_us;
      ctx_->present_stats.present_submit_us += submit_us;
      ctx_->present_stats.present_wait_us += wait_us;
      ctx_->present_stats.present_gpu_wait_us += gpu_wait_us;
      ctx_->present_stats.present_command_acquire_us += command_acquire_us;
      ctx_->present_stats.present_encode_max_us =
          std::max(ctx_->present_stats.present_encode_max_us, encode_us);
      ctx_->present_stats.present_submit_max_us =
          std::max(ctx_->present_stats.present_submit_max_us, submit_us);
      ctx_->present_stats.present_wait_max_us =
          std::max(ctx_->present_stats.present_wait_max_us, wait_us);
      ctx_->present_stats.present_command_acquire_max_us =
          std::max(ctx_->present_stats.present_command_acquire_max_us, command_acquire_us);
    }
  }

  wy_context* ctx_ = nullptr;
  bool presenting_ = false;
  bool presented_ = false;
  bool finished_ = false;
  bool encode_closed_ = false;
  bool submit_measured_ = false;
  bool wait_measured_ = false;
  bool gpu_wait_measured_ = false;
  Clock::time_point mark_ = {};
  Clock::time_point wait_begin_ = {};
  Clock::time_point submit_begin_ = {};
  Clock::time_point command_acquire_begin_ = {};
  Clock::time_point gpu_wait_begin_ = {};
  Clock::duration encode_ = Clock::duration::zero();
  Clock::duration wait_ = Clock::duration::zero();
  Clock::duration submit_ = Clock::duration::zero();
  Clock::duration command_acquire_ = Clock::duration::zero();
  Clock::duration gpu_wait_ = Clock::duration::zero();
};

}  // namespace wenyi::gpu
