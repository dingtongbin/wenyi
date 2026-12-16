// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gpu_glyph_atlas.h"
#include "gpu_tile.h"
#include "gpu_view3d.h"

namespace wenyi::gpu {
GpuState& State() {
  static GpuState state;
  return state;
}

const char* DriverLabel() {
  return State().driver == GpuDriver::kD3D12 ? "SDL3 GPU (D3D12/DXIL)" : "SDL3 GPU (Vulkan/SPIR-V)";
}

void ReleaseTexture(SDL_GPUDevice* device, SDL_GPUTexture** texture) {
  if (device != nullptr && texture != nullptr && *texture != nullptr) {
    SDL_ReleaseGPUTexture(device, *texture);
    *texture = nullptr;
  }
}

void ClearTextureCaches(GpuState& state) {
  if (state.device == nullptr) {
    return;
  }
  for (auto& entry : state.image_textures) {
    ReleaseTexture(state.device, &entry.second);
  }
  for (auto& entry : state.glyph_textures) {
    ReleaseTexture(state.device, &entry.second);
  }
  ReleaseGlyphAtlas(state);
  for (auto& entry : state.gradient_textures) {
    ReleaseTexture(state.device, &entry.second);
  }
  state.image_textures.clear();
  state.glyph_textures.clear();
  state.gradient_textures.clear();
  ReleaseTransientPools(state);
  state.path_geometry_cache.clear();
  state.tile_command_ranges.clear();
  state.tile_range_cache_valid = false;
  ReleaseTileCache(state);
  ReleaseLayerCache(state);
  state.owner_serial = 0;
  state.resource_generation = 0;
}

void Destroy(GpuState& state) {
  if (state.device == nullptr) {
    state.initialized = false;
    state.available = false;
    state.driver = GpuDriver::kVulkan;
    state.shader_format = SDL_GPU_SHADERFORMAT_INVALID;
    return;
  }
  ClearTextureCaches(state);
  ReleaseTexture(state.device, &state.white);
  if (state.white_transfer != nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, state.white_transfer);
    state.white_transfer = nullptr;
  }
  if (state.output_vertex_transfer != nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, state.output_vertex_transfer);
    state.output_vertex_transfer = nullptr;
  }
  ReleaseTexture(state.device, &state.frame_target.texture);
  if (state.sampler_linear != nullptr) {
    SDL_ReleaseGPUSampler(state.device, state.sampler_linear);
    state.sampler_linear = nullptr;
  }
  if (state.sampler_nearest != nullptr) {
    SDL_ReleaseGPUSampler(state.device, state.sampler_nearest);
    state.sampler_nearest = nullptr;
  }
  auto release_pipeline = [&](SDL_GPUGraphicsPipeline** pipeline) {
    if (*pipeline != nullptr) {
      SDL_ReleaseGPUGraphicsPipeline(state.device, *pipeline);
      *pipeline = nullptr;
    }
  };
  release_pipeline(&state.quad_pipeline);
  release_pipeline(&state.glyph_pipeline);
  release_pipeline(&state.rect_pipeline);
  release_pipeline(&state.rect_unclipped_pipeline);
  release_pipeline(&state.path_pipeline);
  release_pipeline(&state.path_mask_pipeline);
  release_pipeline(&state.layer_pipeline);
  release_pipeline(&state.recolor_pipeline);
  release_pipeline(&state.blur_pipeline);
  release_pipeline(&state.composite_pipeline);
  release_pipeline(&state.clear_pipeline);
  release_pipeline(&state.output_pipeline);
  release_pipeline(&state.blit_pipeline);
  release_pipeline(&state.tile_pipeline);
  if (state.output_vertex_buffer != nullptr) {
    SDL_ReleaseGPUBuffer(state.device, state.output_vertex_buffer);
    state.output_vertex_buffer = nullptr;
  }
  for (StreamBuffer& stream : state.vertex_streams) {
    if (stream.buffer != nullptr) {
      SDL_ReleaseGPUBuffer(state.device, stream.buffer);
      stream.buffer = nullptr;
    }
    if (stream.transfer != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, stream.transfer);
      stream.transfer = nullptr;
    }
    stream.capacity = 0;
  }
  for (StreamBuffer& stream : state.segment_streams) {
    if (stream.buffer != nullptr) {
      SDL_ReleaseGPUBuffer(state.device, stream.buffer);
      stream.buffer = nullptr;
    }
    if (stream.transfer != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, stream.transfer);
      stream.transfer = nullptr;
    }
    stream.capacity = 0;
  }
  auto release_shader = [&](SDL_GPUShader** shader) {
    if (*shader != nullptr) {
      SDL_ReleaseGPUShader(state.device, *shader);
      *shader = nullptr;
    }
  };
  release_shader(&state.vertex_shader);
  release_shader(&state.rect_vertex_shader);
  release_shader(&state.quad_shader);
  release_shader(&state.glyph_shader);
  release_shader(&state.rect_shader);
  release_shader(&state.rect_unclipped_shader);
  release_shader(&state.path_shader);
  release_shader(&state.layer_shader);
  release_shader(&state.recolor_shader);
  release_shader(&state.blur_shader);
  release_shader(&state.composite_shader);
  release_shader(&state.output_shader);
  release_shader(&state.blit_shader);
  release_shader(&state.tile_shader);
  for (SDL_Window* window : state.surface_windows) {
    if (window != nullptr) {
      SDL_ReleaseWindowFromGPUDevice(state.device, window);
    }
  }
  state.surface_windows.clear();
  state.surface_configs.clear();
  state.allowed_frames_in_flight = 0;
  state.target_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  state.swapchain_format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  state.output_mode = 0;
  state.output_hdr = false;
  state.frame_width = 0;
  state.frame_height = 0;
  state.frame_valid = false;
  state.frame_analysis.clear();
  state.cached_image.rgba.clear();
  ReleaseView3D(state);
  SDL_DestroyGPUDevice(state.device);
  state.device = nullptr;
  state.initialized = false;
  state.available = false;
  state.driver = GpuDriver::kVulkan;
  state.shader_format = SDL_GPU_SHADERFORMAT_INVALID;
}

bool EnsureStaticGpuResources(GpuState& state) {
  if (state.device == nullptr || !EnsureGpuSamplers(state)) {
    return false;
  }
  const bool need_white_upload = state.white_transfer == nullptr;
  const bool need_output_upload = state.output_vertex_transfer == nullptr;
  if (!need_white_upload && !need_output_upload) {
    return true;
  }
  bool created_white = false;
  bool created_output_buffer = false;
  SDL_GPUTransferBuffer* white_transfer = nullptr;
  SDL_GPUTransferBuffer* output_transfer = nullptr;
  SDL_GPUCommandBuffer* command = nullptr;
  const auto cleanup = [&]() {
    if (command != nullptr) {
      SDL_CancelGPUCommandBuffer(command);
      command = nullptr;
    }
    if (white_transfer != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, white_transfer);
      white_transfer = nullptr;
    }
    if (output_transfer != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, output_transfer);
      output_transfer = nullptr;
    }
    if (created_white && state.white != nullptr) {
      SDL_ReleaseGPUTexture(state.device, state.white);
      state.white = nullptr;
    }
    if (created_output_buffer && state.output_vertex_buffer != nullptr) {
      SDL_ReleaseGPUBuffer(state.device, state.output_vertex_buffer);
      state.output_vertex_buffer = nullptr;
    }
  };
  if (state.white == nullptr) {
    state.white = CreateTexture(state, 1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                SDL_GPU_TEXTUREUSAGE_SAMPLER);
    if (state.white == nullptr) {
      cleanup();
      return false;
    }
    created_white = true;
  }
  const Vertex output_vertices[3] = {
      {-1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 0.5f},
      {3.0f, 1.0f, 2.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.5f, 0.5f},
      {-1.0f, -3.0f, 0.0f, 2.0f, 1.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f, 2.0f, 0.5f, 0.5f},
  };
  if (state.output_vertex_buffer == nullptr) {
    SDL_GPUBufferCreateInfo buffer_info = {};
    buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    buffer_info.size = sizeof(output_vertices);
    state.output_vertex_buffer = SDL_CreateGPUBuffer(state.device, &buffer_info);
    if (state.output_vertex_buffer == nullptr) {
      cleanup();
      return false;
    }
    created_output_buffer = true;
  }
  if (need_white_upload) {
    SDL_GPUTransferBufferCreateInfo transfer_info = {};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = 4;
    white_transfer = SDL_CreateGPUTransferBuffer(state.device, &transfer_info);
    if (white_transfer == nullptr) {
      cleanup();
      return false;
    }
    void* mapped = SDL_MapGPUTransferBuffer(state.device, white_transfer, false);
    if (mapped == nullptr) {
      cleanup();
      return false;
    }
    const uint8_t white_pixel[4] = {255, 255, 255, 255};
    std::memcpy(mapped, white_pixel, 4);
    SDL_UnmapGPUTransferBuffer(state.device, white_transfer);
  }
  if (need_output_upload) {
    SDL_GPUTransferBufferCreateInfo transfer_info = {};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = sizeof(output_vertices);
    output_transfer = SDL_CreateGPUTransferBuffer(state.device, &transfer_info);
    if (output_transfer == nullptr) {
      cleanup();
      return false;
    }
    void* mapped = SDL_MapGPUTransferBuffer(state.device, output_transfer, false);
    if (mapped == nullptr) {
      cleanup();
      return false;
    }
    std::memcpy(mapped, output_vertices, sizeof(output_vertices));
    SDL_UnmapGPUTransferBuffer(state.device, output_transfer);
  }
  command = SDL_AcquireGPUCommandBuffer(state.device);
  if (command == nullptr) {
    cleanup();
    return false;
  }
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) {
    cleanup();
    return false;
  }
  if (need_white_upload) {
    SDL_GPUTextureTransferInfo source = {};
    source.transfer_buffer = white_transfer;
    source.pixels_per_row = 1;
    source.rows_per_layer = 1;
    SDL_GPUTextureRegion destination = {};
    destination.texture = state.white;
    destination.w = 1;
    destination.h = 1;
    destination.d = 1;
    SDL_UploadToGPUTexture(copy, &source, &destination, false);
  }
  if (need_output_upload) {
    SDL_GPUTransferBufferLocation source = {};
    source.transfer_buffer = output_transfer;
    source.offset = 0;
    SDL_GPUBufferRegion destination = {};
    destination.buffer = state.output_vertex_buffer;
    destination.size = sizeof(output_vertices);
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);
  }
  SDL_EndGPUCopyPass(copy);
  const bool submitted = SDL_SubmitGPUCommandBuffer(command);
  command = nullptr;
  if (!submitted) {
    cleanup();
    return false;
  }
  // Submission order makes the copy visible to the next frame command buffer.
  // The tiny transfer buffers stay alive until device destroy so no GPU-idle
  // wait is needed during startup or the first frame.
  if (need_white_upload) {
    state.white_transfer = white_transfer;
    white_transfer = nullptr;
  }
  if (need_output_upload) {
    state.output_vertex_transfer = output_transfer;
    output_transfer = nullptr;
  }
  return true;
}

bool InitializeWithDriver(GpuState& state, GpuDriver driver) {
  if (state.initialized) {
    return state.available;
  }
  state.initialized = true;
  state.driver = driver;
  state.shader_format =
      driver == GpuDriver::kD3D12 ? SDL_GPU_SHADERFORMAT_DXIL : SDL_GPU_SHADERFORMAT_SPIRV;
  const char* backend_name = driver == GpuDriver::kD3D12 ? "direct3d12" : "vulkan";
  if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
    return false;
  }
  state.device = SDL_CreateGPUDevice(state.shader_format, false, backend_name);
  if (state.device == nullptr) {
    return false;
  }
  // Shaders, pipelines, samplers, and View3D resources are created on first
  // use so an idle context does not compile or allocate features it never draws.
  state.available = true;
  return true;
}

bool PrepareDevice(GpuState& state, const char* requested_driver) {
  bool known = false;
  const GpuDriver requested = NormalizeDriver(requested_driver, &known);
  if (!known) {
    return false;
  }
  if (state.device != nullptr && state.driver != requested) {
    // The GPU device is process-wide. A second context may not silently destroy
    // the device another window is presenting to; explicit selection fails.
    return false;
  }
  if (state.available && state.device != nullptr) {
    return true;
  }
  if (state.initialized || state.device != nullptr) {
    Destroy(state);
  }
  return InitializeWithDriver(state, requested);
}

bool Initialize(GpuState& state) { return PrepareDevice(state, nullptr); }

}  // namespace wenyi::gpu

namespace wenyi {

bool GpuAvailable() {
  gpu::GpuState& state = gpu::State();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.available && state.device != nullptr) {
    return true;
  }
  if (gpu::Initialize(state)) {
    return true;
  }
  // Probe the DXIL/D3D12 backend when the default Vulkan device is unavailable
  // so a wy_config.gpu_driver="d3d12" context can still start. PrepareDevice
  // recreates the device for the driver the context actually requested.
  return gpu::PrepareDevice(state, "d3d12");
}

const char* GpuDriverLabel() { return gpu::DriverLabel(); }

}  // namespace wenyi
