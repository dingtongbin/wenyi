// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_executor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

#include "core/internal.h"
#include "gpu3d_shaders.h"
#include "gpu3d_shaders_dxil.h"
#include "gpu_view3d.h"

namespace wenyi::gpu {

Executor::Executor(SDL_GPUDevice* device, SDL_GPUCommandBuffer* command,
                   SDL_GPUBuffer* vertex_buffer, SDL_GPUBuffer* segment_buffer, GpuState& state,
                   uint32_t width, uint32_t height)
    : device_(device),
      command_(command),
      vertex_buffer_(vertex_buffer),
      segment_buffer_(segment_buffer),
      state_(state),
      width_(width),
      height_(height) {}

Executor::~Executor() { EndPass(); }

void Executor::Execute(const std::vector<Op>& ops, const std::vector<SDL_Rect>& scissors) {
  for (const Op& op : ops) {
    if (op.kind == OpKind::kView3DPass) {
      EndPass();
      ExecuteView3DPass(command_, state_, op);
      continue;
    }
    if (op.kind == OpKind::kCopy) {
      EndPass();
      SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command_);
      SDL_GPUTextureLocation source = {};
      source.texture = op.copy_source;
      source.mip_level = 0;
      source.layer = 0;
      source.x = static_cast<Uint32>(op.copy_source_x);
      source.y = static_cast<Uint32>(op.copy_source_y);
      source.z = 0;
      SDL_GPUTextureLocation destination = {};
      destination.texture = op.copy_destination;
      destination.mip_level = 0;
      destination.layer = 0;
      destination.x = static_cast<Uint32>(op.copy_destination_x);
      destination.y = static_cast<Uint32>(op.copy_destination_y);
      destination.z = 0;
      const uint32_t copy_width = op.copy_width != 0 ? op.copy_width : width_;
      const uint32_t copy_height = op.copy_height != 0 ? op.copy_height : height_;
      SDL_CopyGPUTextureToTexture(copy, &source, &destination, copy_width, copy_height, 1, false);
      SDL_EndGPUCopyPass(copy);
      continue;
    }
    if (op.target == nullptr) {
      continue;
    }
    if (op.kind == OpKind::kClear) {
      if (current_target_ != op.target->texture || op.target->needs_clear) {
        BeginPass(op.target);
      }
      continue;
    }
    if (current_target_ != op.target->texture || current_target_ == nullptr) {
      BeginPass(op.target);
    }
    SDL_GPUGraphicsPipeline* pipeline = PipelineFor(op.pipeline);
    if (pipeline == nullptr) {
      continue;
    }
    // SDL marks descriptor bindings dirty on every pipeline bind, even for the
    // same pipeline. Re-binding only on state changes keeps consecutive draws
    // that share a pipeline and sampler set from rebuilding descriptor sets.
    if (pipeline != bound_pipeline_) {
      SDL_BindGPUGraphicsPipeline(pass_, pipeline);
      bound_pipeline_ = pipeline;
    }
    if (vertex_buffer_ != bound_vertex_buffer_) {
      SDL_GPUBufferBinding binding = {};
      binding.buffer = vertex_buffer_;
      binding.offset = 0;
      SDL_BindGPUVertexBuffers(pass_, 0, &binding, 1);
      bound_vertex_buffer_ = vertex_buffer_;
    }
    SDL_GPUTextureSamplerBinding samplers[4] = {};
    SDL_GPUTexture* textures[4] = {op.texture0, op.texture1, op.texture2, op.texture3};
    for (int index = 0; index < 4; ++index) {
      samplers[index].texture = textures[index] != nullptr ? textures[index] : state_.white;
      samplers[index].sampler =
          index == 0 && op.sampler0 != nullptr ? op.sampler0 : state_.sampler_linear;
    }
    bool samplers_changed = !samplers_bound_;
    if (!samplers_changed) {
      for (int index = 0; index < 4; ++index) {
        if (sampler_textures_[index] != samplers[index].texture ||
            sampler_handles_[index] != samplers[index].sampler) {
          samplers_changed = true;
          break;
        }
      }
    }
    if (samplers_changed) {
      SDL_BindGPUFragmentSamplers(pass_, 0, samplers, 4);
      for (int index = 0; index < 4; ++index) {
        sampler_textures_[index] = samplers[index].texture;
        sampler_handles_[index] = samplers[index].sampler;
      }
      samplers_bound_ = true;
    }
    if ((op.pipeline == PipelineKind::kPath || op.pipeline == PipelineKind::kPathMask) &&
        segment_buffer_ != nullptr && bound_storage_buffer_ != segment_buffer_) {
      SDL_BindGPUFragmentStorageBuffers(pass_, 0, &segment_buffer_, 1);
      bound_storage_buffer_ = segment_buffer_;
    }
    const uint32_t target_width = op.target->width != 0 ? op.target->width : width_;
    const uint32_t target_height = op.target->height != 0 ? op.target->height : height_;
    const SDL_Rect full_scissor = {0, 0, static_cast<int>(target_width),
                                   static_cast<int>(target_height)};
    const auto draw = [&](const SDL_Rect& scissor) {
      if (!scissor_bound_ || scissor_.x != scissor.x || scissor_.y != scissor.y ||
          scissor_.w != scissor.w || scissor_.h != scissor.h) {
        SDL_SetGPUScissor(pass_, &scissor);
        scissor_ = scissor;
        scissor_bound_ = true;
      }
      if (op.uniform_size > 0) {
        SDL_PushGPUFragmentUniformData(command_, 0, op.uniform.data(), op.uniform_size);
      }
      SDL_DrawGPUPrimitives(pass_, op.vertex_count, 1, op.first_vertex, 0);
    };
    if (op.scissor_count == 0 || scissors.empty()) {
      draw(full_scissor);
    } else {
      for (uint32_t index = 0; index < op.scissor_count; ++index) {
        const size_t scissor_index = static_cast<size_t>(op.scissor_offset) + index;
        if (scissor_index < scissors.size()) {
          draw(scissors[scissor_index]);
        }
      }
    }
  }
  EndPass();
}

SDL_GPUGraphicsPipeline* Executor::PipelineFor(PipelineKind kind) const {
  switch (kind) {
    case PipelineKind::kQuad:
      return state_.quad_pipeline;
    case PipelineKind::kGlyph:
      return state_.glyph_pipeline;
    case PipelineKind::kRect:
      return state_.rect_pipeline;
    case PipelineKind::kPath:
      return state_.path_pipeline;
    case PipelineKind::kPathMask:
      return state_.path_mask_pipeline;
    case PipelineKind::kLayer:
      return state_.layer_pipeline;
    case PipelineKind::kRecolor:
      return state_.recolor_pipeline;
    case PipelineKind::kBlur:
      return state_.blur_pipeline;
    case PipelineKind::kComposite:
      return state_.composite_pipeline;
    case PipelineKind::kClear:
      return state_.clear_pipeline;
  }
  return nullptr;
}

void Executor::BeginPass(Target* target) {
  EndPass();
  SDL_GPUColorTargetInfo info = {};
  info.texture = target->texture;
  info.mip_level = 0;
  info.layer_or_depth_plane = 0;
  info.clear_color = target->clear_color;
  info.load_op = target->needs_clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
  info.store_op = SDL_GPU_STOREOP_STORE;
  pass_ = SDL_BeginGPURenderPass(command_, &info, 1, nullptr);
  bound_pipeline_ = nullptr;
  bound_vertex_buffer_ = nullptr;
  bound_storage_buffer_ = nullptr;
  samplers_bound_ = false;
  scissor_bound_ = false;
  if (pass_ != nullptr) {
    const uint32_t viewport_width = target->width != 0 ? target->width : width_;
    const uint32_t viewport_height = target->height != 0 ? target->height : height_;
    // SDL_BeginGPURenderPass installs a default viewport and scissor covering
    // the whole attachment texture. Bounded pooled targets can be smaller than
    // their backing texture, so only those need an explicit viewport.
    const bool matches_attachment = target->texture_width == viewport_width &&
                                    target->texture_height == viewport_height &&
                                    viewport_width != 0 && viewport_height != 0;
    if (!matches_attachment) {
      SDL_GPUViewport viewport = {};
      viewport.x = 0.0f;
      viewport.y = 0.0f;
      viewport.w = static_cast<float>(viewport_width);
      viewport.h = static_cast<float>(viewport_height);
      viewport.min_depth = 0.0f;
      viewport.max_depth = 1.0f;
      SDL_SetGPUViewport(pass_, &viewport);
    } else {
      scissor_ =
          SDL_Rect{0, 0, static_cast<int>(viewport_width), static_cast<int>(viewport_height)};
      scissor_bound_ = true;
    }
  }
  target->needs_clear = false;
  current_target_ = target->texture;
}

void Executor::EndPass() {
  if (pass_ != nullptr) {
    SDL_EndGPURenderPass(pass_);
    pass_ = nullptr;
  }
  current_target_ = nullptr;
}

}  // namespace wenyi::gpu

// The View3D pass lives in the executor translation unit to keep the existing
// build source list unchanged; see gpu_view3d_impl.inc.
#include "gpu_view3d_impl.inc"
