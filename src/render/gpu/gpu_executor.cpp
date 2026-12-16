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
  for (size_t index = 0; index < ops.size();) {
    const Op& op = ops[index];
    if (op.kind == OpKind::kView3DPass) {
      EndPass();
      ExecuteView3DPass(command_, state_, op);
      ++index;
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
      ++index;
      continue;
    }
    if (op.target == nullptr) {
      ++index;
      continue;
    }
    if (op.kind == OpKind::kClear) {
      if (current_target_ != op.target->texture || op.target->needs_clear) {
        BeginPass(op.target);
      }
      ++index;
      continue;
    }
    if (current_target_ != op.target->texture || current_target_ == nullptr) {
      BeginPass(op.target);
    }
    if (op.pipeline == PipelineKind::kRect || op.pipeline == PipelineKind::kRectUnclipped) {
      if (op.vertex_count == 0) {
        ++index;
        continue;
      }
      if (!BindOpState(op, false)) {
        ++index;
        continue;
      }
      // Consecutive rounded-rect draws sharing target, clip texture and damage
      // scissor list are issued as instanced batches from one vertex uniform
      // push. Each instance carries the exact padded-quad corner values the
      // vertex-buffer path would have staged, so pixel output is unchanged.
      size_t end = index + 1;
      while (end < ops.size()) {
        const Op& next = ops[end];
        if (next.kind != OpKind::kDraw ||
            (next.pipeline != PipelineKind::kRect &&
             next.pipeline != PipelineKind::kRectUnclipped) ||
            next.pipeline != op.pipeline || next.target != op.target || next.vertex_count == 0) {
          break;
        }
        if (next.texture0 != op.texture0 || next.texture1 != op.texture1 ||
            next.texture2 != op.texture2 || next.texture3 != op.texture3 ||
            next.sampler0 != op.sampler0 || next.scissor_count != op.scissor_count) {
          break;
        }
        bool same_scissors = true;
        for (uint32_t offset = 0; offset < op.scissor_count; ++offset) {
          const size_t left = static_cast<size_t>(op.scissor_offset) + offset;
          const size_t right = static_cast<size_t>(next.scissor_offset) + offset;
          if (left >= scissors.size() || right >= scissors.size() ||
              scissors[left].x != scissors[right].x || scissors[left].y != scissors[right].y ||
              scissors[left].w != scissors[right].w || scissors[left].h != scissors[right].h) {
            same_scissors = false;
            break;
          }
        }
        if (!same_scissors) {
          break;
        }
        ++end;
      }
      const uint32_t target_width = op.target->width != 0 ? op.target->width : width_;
      const uint32_t target_height = op.target->height != 0 ? op.target->height : height_;
      const SDL_Rect full_scissor = {0, 0, static_cast<int>(target_width),
                                     static_cast<int>(target_height)};
      const std::vector<RectBatchInstance>& instances = state_.frame_scratch.rect_instances;
      size_t cursor = index;
      while (cursor < end) {
        size_t count = std::min<size_t>(kMaxRectBatchInstances, end - cursor);
        std::array<RectBatchInstance, kMaxRectBatchInstances> batch;
        for (size_t item = 0; item < count; ++item) {
          const uint32_t rect_index = ops[cursor + item].rect_index;
          if (rect_index < instances.size()) {
            batch[item] = instances[rect_index];
          }
        }
        SDL_PushGPUVertexUniformData(command_, 0, batch.data(),
                                     static_cast<Uint32>(count * sizeof(RectBatchInstance)));
        const auto draw_batch = [&](const SDL_Rect& scissor) {
          ApplyScissor(scissor);
          SDL_DrawGPUPrimitives(pass_, 6, static_cast<Uint32>(count), 0, 0);
        };
        if (op.scissor_count == 0 || scissors.empty()) {
          draw_batch(full_scissor);
        } else {
          for (uint32_t offset = 0; offset < op.scissor_count; ++offset) {
            const size_t scissor_index = static_cast<size_t>(op.scissor_offset) + offset;
            if (scissor_index < scissors.size()) {
              draw_batch(scissors[scissor_index]);
            }
          }
        }
        cursor += count;
      }
      index = end;
      continue;
    }
    if (!BindOpState(op, true)) {
      ++index;
      continue;
    }
    const uint32_t target_width = op.target->width != 0 ? op.target->width : width_;
    const uint32_t target_height = op.target->height != 0 ? op.target->height : height_;
    const SDL_Rect full_scissor = {0, 0, static_cast<int>(target_width),
                                   static_cast<int>(target_height)};
    const auto draw = [&](const SDL_Rect& scissor) {
      ApplyScissor(scissor);
      if (op.uniform_size > 0) {
        SDL_PushGPUFragmentUniformData(command_, 0, op.uniform.data(), op.uniform_size);
      }
      SDL_DrawGPUPrimitives(pass_, op.vertex_count, 1, op.first_vertex, 0);
    };
    if (op.scissor_count == 0 || scissors.empty()) {
      draw(full_scissor);
    } else {
      for (uint32_t offset = 0; offset < op.scissor_count; ++offset) {
        const size_t scissor_index = static_cast<size_t>(op.scissor_offset) + offset;
        if (scissor_index < scissors.size()) {
          draw(scissors[scissor_index]);
        }
      }
    }
    ++index;
  }
  EndPass();
}

bool Executor::BindOpState(const Op& op, bool use_vertex_buffer) {
  SDL_GPUGraphicsPipeline* pipeline = PipelineFor(op.pipeline);
  if (pipeline == nullptr) {
    return false;
  }
  // SDL marks descriptor bindings dirty on every pipeline bind, even for the
  // same pipeline. Re-binding only on state changes keeps consecutive draws
  // that share a pipeline and sampler set from rebuilding descriptor sets.
  if (pipeline != bound_pipeline_) {
    SDL_BindGPUGraphicsPipeline(pass_, pipeline);
    bound_pipeline_ = pipeline;
  }
  if (use_vertex_buffer && vertex_buffer_ != bound_vertex_buffer_) {
    SDL_GPUBufferBinding binding = {};
    binding.buffer = vertex_buffer_;
    binding.offset = 0;
    SDL_BindGPUVertexBuffers(pass_, 0, &binding, 1);
    bound_vertex_buffer_ = vertex_buffer_;
  }
  SDL_GPUTextureSamplerBinding samplers[4] = {};
  uint32_t sampler_count = 4;
  SDL_GPUSampler* linear = state_.sampler_linear;
  SDL_GPUSampler* first_sampler = op.sampler0 != nullptr ? op.sampler0 : linear;
  SDL_GPUTexture* white = state_.white;
  const auto texture_or_white = [white](SDL_GPUTexture* texture) {
    return texture != nullptr ? texture : white;
  };
  switch (op.pipeline) {
    case PipelineKind::kRect:
      // Clipped rect fragment shader samples only the clip mask.
      sampler_count = 1;
      samplers[0].texture = texture_or_white(op.texture2);
      samplers[0].sampler = linear;
      break;
    case PipelineKind::kRectUnclipped:
      // Unclipped rect shader declares zero samplers; nothing to bind.
      sampler_count = 0;
      break;
    case PipelineKind::kGlyph:
    case PipelineKind::kQuad:
    case PipelineKind::kClear:
      // Two-sampler shaders: u_texture (slot 0) and u_clip (slot 1).
      sampler_count = 2;
      samplers[0].texture = texture_or_white(op.texture0);
      samplers[0].sampler = first_sampler;
      samplers[1].texture = texture_or_white(op.texture2);
      samplers[1].sampler = linear;
      break;
    case PipelineKind::kLayer:
    case PipelineKind::kRecolor:
    case PipelineKind::kBlur:
      sampler_count = 1;
      samplers[0].texture = texture_or_white(op.texture0);
      samplers[0].sampler = first_sampler;
      break;
    case PipelineKind::kComposite:
      // u_texture (layer) and u_dst (destination snapshot).
      sampler_count = 2;
      samplers[0].texture = texture_or_white(op.texture0);
      samplers[0].sampler = first_sampler;
      samplers[1].texture = texture_or_white(op.texture3);
      samplers[1].sampler = linear;
      break;
    default:
      sampler_count = 4;
      samplers[0].texture = texture_or_white(op.texture0);
      samplers[0].sampler = first_sampler;
      samplers[1].texture = texture_or_white(op.texture1);
      samplers[1].sampler = linear;
      samplers[2].texture = texture_or_white(op.texture2);
      samplers[2].sampler = linear;
      samplers[3].texture = texture_or_white(op.texture3);
      samplers[3].sampler = linear;
      break;
  }
  if (sampler_count > 0) {
    bool samplers_changed = !samplers_bound_ || bound_sampler_count_ != sampler_count;
    if (!samplers_changed) {
      for (uint32_t index = 0; index < sampler_count; ++index) {
        if (sampler_textures_[index] != samplers[index].texture ||
            sampler_handles_[index] != samplers[index].sampler) {
          samplers_changed = true;
          break;
        }
      }
    }
    if (samplers_changed) {
      SDL_BindGPUFragmentSamplers(pass_, 0, samplers, sampler_count);
      for (uint32_t index = 0; index < sampler_count; ++index) {
        sampler_textures_[index] = samplers[index].texture;
        sampler_handles_[index] = samplers[index].sampler;
      }
      bound_sampler_count_ = sampler_count;
      samplers_bound_ = true;
    }
  }
  if ((op.pipeline == PipelineKind::kPath || op.pipeline == PipelineKind::kPathMask) &&
      segment_buffer_ != nullptr && bound_storage_buffer_ != segment_buffer_) {
    SDL_BindGPUFragmentStorageBuffers(pass_, 0, &segment_buffer_, 1);
    bound_storage_buffer_ = segment_buffer_;
  }
  return true;
}

void Executor::ApplyScissor(const SDL_Rect& scissor) {
  if (!scissor_bound_ || scissor_.x != scissor.x || scissor_.y != scissor.y ||
      scissor_.w != scissor.w || scissor_.h != scissor.h) {
    SDL_SetGPUScissor(pass_, &scissor);
    scissor_ = scissor;
    scissor_bound_ = true;
  }
}

SDL_GPUGraphicsPipeline* Executor::PipelineFor(PipelineKind kind) const {
  switch (kind) {
    case PipelineKind::kQuad:
      return state_.quad_pipeline;
    case PipelineKind::kGlyph:
      return state_.glyph_pipeline;
    case PipelineKind::kRect:
      return state_.rect_pipeline;
    case PipelineKind::kRectUnclipped:
      return state_.rect_unclipped_pipeline;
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
  bound_sampler_count_ = 0;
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
