// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_internal.h"

#include <cstddef>
#include <cstring>

#include "gpu_tile.h"

namespace wenyi::gpu {

SDL_GPUShader* CreateShader(GpuState& state, const unsigned char* code,
                            unsigned long long code_size, SDL_GPUShaderStage stage,
                            uint32_t samplers, uint32_t storage_buffers, uint32_t uniform_buffers,
                            SDL_GPUShaderFormat format) {
  SDL_GPUShaderCreateInfo info = {};
  info.code = code;
  info.code_size = static_cast<size_t>(code_size);
  info.entrypoint = "main";
  info.format = format;
  info.stage = stage;
  info.num_samplers = samplers;
  info.num_storage_buffers = storage_buffers;
  info.num_uniform_buffers = uniform_buffers;
  return SDL_CreateGPUShader(state.device, &info);
}

SDL_GPUGraphicsPipeline* CreatePipeline(GpuState& state, SDL_GPUShader* vertex,
                                        SDL_GPUShader* fragment, SDL_GPUTextureFormat format,
                                        bool blend, bool vertex_input) {
  SDL_GPUGraphicsPipelineCreateInfo info = {};
  SDL_GPUVertexBufferDescription buffer = {};
  buffer.slot = 0;
  buffer.pitch = sizeof(Vertex);
  buffer.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
  SDL_GPUVertexAttribute attributes[6] = {};
  attributes[0].location = 0;
  attributes[0].buffer_slot = 0;
  attributes[0].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[0].offset = offsetof(Vertex, x);
  attributes[1].location = 1;
  attributes[1].buffer_slot = 0;
  attributes[1].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[1].offset = offsetof(Vertex, u);
  attributes[2].location = 2;
  attributes[2].buffer_slot = 0;
  attributes[2].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4;
  attributes[2].offset = offsetof(Vertex, r);
  attributes[3].location = 3;
  attributes[3].buffer_slot = 0;
  attributes[3].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[3].offset = offsetof(Vertex, lx);
  attributes[4].location = 4;
  attributes[4].buffer_slot = 0;
  attributes[4].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[4].offset = offsetof(Vertex, su);
  attributes[5].location = 5;
  attributes[5].buffer_slot = 0;
  attributes[5].format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2;
  attributes[5].offset = offsetof(Vertex, cu);
  info.vertex_shader = vertex;
  info.fragment_shader = fragment;
  if (vertex_input) {
    info.vertex_input_state.vertex_buffer_descriptions = &buffer;
    info.vertex_input_state.num_vertex_buffers = 1;
    info.vertex_input_state.vertex_attributes = attributes;
    info.vertex_input_state.num_vertex_attributes = 6;
  }
  info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
  info.multisample_state.sample_count = SDL_GPU_SAMPLECOUNT_1;
  info.target_info.color_target_descriptions = nullptr;
  SDL_GPUColorTargetDescription target = {};
  target.format = format;
  if (blend) {
    target.blend_state.enable_blend = true;
    target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
    target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
    target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
    target.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G |
                                          SDL_GPU_COLORCOMPONENT_B | SDL_GPU_COLORCOMPONENT_A;
  }
  info.target_info.color_target_descriptions = &target;
  info.target_info.num_color_targets = 1;
  return SDL_CreateGPUGraphicsPipeline(state.device, &info);
}

void ReleasePipelines(GpuState& state) {
  auto release = [&](SDL_GPUGraphicsPipeline** pipeline) {
    if (pipeline != nullptr && *pipeline != nullptr) {
      SDL_ReleaseGPUGraphicsPipeline(state.device, *pipeline);
      *pipeline = nullptr;
    }
  };
  release(&state.quad_pipeline);
  release(&state.glyph_pipeline);
  release(&state.rect_pipeline);
  release(&state.rect_unclipped_pipeline);
  release(&state.path_pipeline);
  release(&state.path_mask_pipeline);
  release(&state.layer_pipeline);
  release(&state.recolor_pipeline);
  release(&state.blur_pipeline);
  release(&state.composite_pipeline);
  release(&state.clear_pipeline);
  release(&state.output_pipeline);
  release(&state.blit_pipeline);
  release(&state.tile_pipeline);
}

bool CreatePipelines(GpuState& state, SDL_GPUTextureFormat format) {
  ReleasePipelines(state);
  state.quad_pipeline = CreatePipeline(state, state.vertex_shader, state.quad_shader, format, true);
  state.glyph_pipeline =
      CreatePipeline(state, state.vertex_shader, state.glyph_shader, format, true);
  state.rect_pipeline =
      CreatePipeline(state, state.rect_vertex_shader, state.rect_shader, format, true, false);
  state.rect_unclipped_pipeline = CreatePipeline(state, state.rect_vertex_shader,
                                                 state.rect_unclipped_shader, format, true, false);
  state.path_pipeline = CreatePipeline(state, state.vertex_shader, state.path_shader, format, true);
  state.path_mask_pipeline = CreatePipeline(state, state.vertex_shader, state.path_shader,
                                            SDL_GPU_TEXTUREFORMAT_R8_UNORM, false);
  state.layer_pipeline =
      CreatePipeline(state, state.vertex_shader, state.layer_shader, format, true);
  state.recolor_pipeline =
      CreatePipeline(state, state.vertex_shader, state.recolor_shader, format, false);
  state.blur_pipeline =
      CreatePipeline(state, state.vertex_shader, state.blur_shader, format, false);
  state.composite_pipeline =
      CreatePipeline(state, state.vertex_shader, state.composite_shader, format, false);
  state.clear_pipeline =
      CreatePipeline(state, state.vertex_shader, state.quad_shader, format, false);
  state.blit_pipeline =
      CreatePipeline(state, state.vertex_shader, state.blit_shader, format, false);
  state.tile_pipeline =
      CreatePipeline(state, state.vertex_shader, state.tile_shader, format, false);
  return state.quad_pipeline != nullptr && state.glyph_pipeline != nullptr &&
         state.rect_pipeline != nullptr && state.rect_unclipped_pipeline != nullptr &&
         state.path_pipeline != nullptr && state.path_mask_pipeline != nullptr &&
         state.layer_pipeline != nullptr && state.recolor_pipeline != nullptr &&
         state.blur_pipeline != nullptr && state.composite_pipeline != nullptr &&
         state.clear_pipeline != nullptr && state.blit_pipeline != nullptr &&
         state.tile_pipeline != nullptr;
}

bool SetOutputFormat(GpuState& state, SDL_GPUTextureFormat swapchain_format, int output_mode) {
  if (state.device == nullptr) {
    return false;
  }
  const SDL_GPUTextureFormat working_format =
      output_mode == 0 ? swapchain_format : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  if (state.target_format == working_format && state.swapchain_format == swapchain_format &&
      state.output_mode == output_mode && state.quad_pipeline != nullptr &&
      state.tile_pipeline != nullptr && (output_mode == 0 || state.output_pipeline != nullptr)) {
    return true;
  }
  if (!CreatePipelines(state, working_format)) {
    return false;
  }
  if (output_mode != 0) {
    if (state.output_shader == nullptr) {
      return false;
    }
    state.output_pipeline =
        CreatePipeline(state, state.vertex_shader, state.output_shader, swapchain_format, false);
    if (state.output_pipeline == nullptr) {
      return false;
    }
  }
  state.target_format = working_format;
  state.swapchain_format = swapchain_format;
  state.output_mode = output_mode;
  state.output_hdr = output_mode == 1;
  if (state.frame_target.texture != nullptr) {
    SDL_ReleaseGPUTexture(state.device, state.frame_target.texture);
    state.frame_target.texture = nullptr;
  }
  ReleaseTileCache(state);
  state.frame_width = 0;
  state.frame_height = 0;
  state.frame_valid = false;
  state.frame_analysis.clear();
  state.cached_image.rgba.clear();
  return true;
}

bool UploadOutputVertices(GpuState& state) {
  const Vertex vertices[3] = {
      {-1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0.5f},
      {3.0f, 1.0f, 2.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.5f, 0.5f},
      {-1.0f, -3.0f, 0.0f, 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 2.0f, 0.5f, 0.5f},
  };
  SDL_GPUBufferCreateInfo buffer_info = {};
  buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
  buffer_info.size = sizeof(vertices);
  state.output_vertex_buffer = SDL_CreateGPUBuffer(state.device, &buffer_info);
  if (state.output_vertex_buffer == nullptr) {
    return false;
  }
  SDL_GPUTransferBufferCreateInfo transfer_info = {};
  transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  transfer_info.size = sizeof(vertices);
  SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(state.device, &transfer_info);
  if (transfer == nullptr) {
    return false;
  }
  void* mapped = SDL_MapGPUTransferBuffer(state.device, transfer, false);
  if (mapped == nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, transfer);
    return false;
  }
  std::memcpy(mapped, vertices, sizeof(vertices));
  SDL_UnmapGPUTransferBuffer(state.device, transfer);
  SDL_GPUCommandBuffer* command = SDL_AcquireGPUCommandBuffer(state.device);
  if (command == nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, transfer);
    return false;
  }
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
  SDL_GPUTransferBufferLocation source = {};
  source.transfer_buffer = transfer;
  source.offset = 0;
  SDL_GPUBufferRegion destination = {};
  destination.buffer = state.output_vertex_buffer;
  destination.size = sizeof(vertices);
  SDL_UploadToGPUBuffer(copy, &source, &destination, false);
  SDL_EndGPUCopyPass(copy);
  SDL_SubmitGPUCommandBuffer(command);
  SDL_WaitForGPUIdle(state.device);
  SDL_ReleaseGPUTransferBuffer(state.device, transfer);
  return true;
}

}  // namespace wenyi::gpu
