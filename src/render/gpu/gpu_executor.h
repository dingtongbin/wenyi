// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cstdint>
#include <vector>

#include "gpu_internal.h"

namespace wenyi::gpu {

class Executor {
 public:
  Executor(SDL_GPUDevice* device, SDL_GPUCommandBuffer* command, SDL_GPUBuffer* vertex_buffer,
           SDL_GPUBuffer* segment_buffer, GpuState& state, uint32_t width, uint32_t height);
  ~Executor();

  // Returns false when an op cannot be executed (for example a lazily created
  // pipeline failed to compile) so the caller can cancel the frame instead of
  // silently dropping draws.
  bool Execute(const std::vector<Op>& ops, const std::vector<SDL_Rect>& scissors);

 private:
  bool BindOpState(const Op& op, bool use_vertex_buffer);
  void ApplyScissor(const SDL_Rect& scissor);
  void BeginPass(Target* target);
  void EndPass();

  SDL_GPUDevice* device_ = nullptr;
  SDL_GPUCommandBuffer* command_ = nullptr;
  SDL_GPUBuffer* vertex_buffer_ = nullptr;
  SDL_GPUBuffer* segment_buffer_ = nullptr;
  GpuState& state_;
  uint32_t width_ = 0;
  uint32_t height_ = 0;
  SDL_GPURenderPass* pass_ = nullptr;
  SDL_GPUTexture* current_target_ = nullptr;
  SDL_GPUGraphicsPipeline* bound_pipeline_ = nullptr;
  SDL_GPUBuffer* bound_vertex_buffer_ = nullptr;
  SDL_GPUBuffer* bound_storage_buffer_ = nullptr;
  SDL_GPUTexture* sampler_textures_[4] = {};
  SDL_GPUSampler* sampler_handles_[4] = {};
  uint32_t bound_sampler_count_ = 4;
  SDL_Rect scissor_ = {};
  bool samplers_bound_ = false;
  bool scissor_bound_ = false;
};

}  // namespace wenyi::gpu
