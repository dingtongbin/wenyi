// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_internal.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "gpu2d_shaders.h"
#include "gpu2d_shaders_dxil.h"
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
  for (auto& pool : state.transient_pools) {
    for (auto& entry : pool) ReleaseTexture(state.device, &entry.texture);
    pool.clear();
  }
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
  ReleaseView3D(state);
  SDL_DestroyGPUDevice(state.device);
  state.device = nullptr;
  state.initialized = false;
  state.available = false;
  state.driver = GpuDriver::kVulkan;
  state.shader_format = SDL_GPU_SHADERFORMAT_INVALID;
}

SDL_GPUTexture* CreateTexture(GpuState& state, uint32_t width, uint32_t height,
                              SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage) {
  SDL_GPUTextureCreateInfo info = {};
  info.type = SDL_GPU_TEXTURETYPE_2D;
  info.format = format;
  info.usage = usage;
  info.width = width;
  info.height = height;
  info.layer_count_or_depth = 1;
  info.num_levels = 1;
  info.sample_count = SDL_GPU_SAMPLECOUNT_1;
  return SDL_CreateGPUTexture(state.device, &info);
}

bool UploadWhite(GpuState& state) {
  const uint8_t white_pixel[4] = {255, 255, 255, 255};
  state.white = CreateTexture(state, 1, 1, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                              SDL_GPU_TEXTUREUSAGE_SAMPLER);
  if (state.white == nullptr) {
    return false;
  }
  SDL_GPUTransferBufferCreateInfo transfer_info = {};
  transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
  transfer_info.size = 4;
  SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(state.device, &transfer_info);
  if (transfer == nullptr) {
    return false;
  }
  void* mapped = SDL_MapGPUTransferBuffer(state.device, transfer, false);
  if (mapped == nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, transfer);
    return false;
  }
  std::memcpy(mapped, white_pixel, 4);
  SDL_UnmapGPUTransferBuffer(state.device, transfer);
  SDL_GPUCommandBuffer* command = SDL_AcquireGPUCommandBuffer(state.device);
  if (command == nullptr) {
    SDL_ReleaseGPUTransferBuffer(state.device, transfer);
    return false;
  }
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
  SDL_GPUTextureTransferInfo source = {};
  source.transfer_buffer = transfer;
  source.pixels_per_row = 1;
  source.rows_per_layer = 1;
  SDL_GPUTextureRegion destination = {};
  destination.texture = state.white;
  destination.w = 1;
  destination.h = 1;
  destination.d = 1;
  SDL_UploadToGPUTexture(copy, &source, &destination, false);
  SDL_EndGPUCopyPass(copy);
  SDL_SubmitGPUCommandBuffer(command);
  SDL_WaitForGPUIdle(state.device);
  SDL_ReleaseGPUTransferBuffer(state.device, transfer);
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
  const bool dxil = driver == GpuDriver::kD3D12;
  const SDL_GPUShaderFormat format = state.shader_format;
  auto make_shader = [&](const unsigned char* spirv, unsigned long long spirv_size,
                         const unsigned char* dxil_code, unsigned long long dxil_size,
                         SDL_GPUShaderStage stage, uint32_t samplers, uint32_t storage_buffers,
                         uint32_t uniform_buffers) {
    return CreateShader(state, dxil ? dxil_code : spirv, dxil ? dxil_size : spirv_size, stage,
                        samplers, storage_buffers, uniform_buffers, format);
  };
  state.vertex_shader = make_shader(
      gpu_shaders::kGpu2dVertex, gpu_shaders::kGpu2dVertex_size, gpu_shaders::kGpu2dVertexDxil,
      gpu_shaders::kGpu2dVertexDxil_size, SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 0);
  state.rect_vertex_shader =
      make_shader(gpu_shaders::kGpu2dRectVertex, gpu_shaders::kGpu2dRectVertex_size,
                  gpu_shaders::kGpu2dRectVertexDxil, gpu_shaders::kGpu2dRectVertexDxil_size,
                  SDL_GPU_SHADERSTAGE_VERTEX, 0, 0, 1);
  state.quad_shader = make_shader(gpu_shaders::kGpu2dQuad, gpu_shaders::kGpu2dQuad_size,
                                  gpu_shaders::kGpu2dQuadDxil, gpu_shaders::kGpu2dQuadDxil_size,
                                  SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 0);
  state.glyph_shader = make_shader(gpu_shaders::kGpu2dGlyph, gpu_shaders::kGpu2dGlyph_size,
                                   gpu_shaders::kGpu2dGlyphDxil, gpu_shaders::kGpu2dGlyphDxil_size,
                                   SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 0);
  state.rect_shader = make_shader(gpu_shaders::kGpu2dRect, gpu_shaders::kGpu2dRect_size,
                                  gpu_shaders::kGpu2dRectDxil, gpu_shaders::kGpu2dRectDxil_size,
                                  SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
  state.rect_unclipped_shader =
      make_shader(gpu_shaders::kGpu2dRectUnclipped, gpu_shaders::kGpu2dRectUnclipped_size,
                  gpu_shaders::kGpu2dRectUnclippedDxil, gpu_shaders::kGpu2dRectUnclippedDxil_size,
                  SDL_GPU_SHADERSTAGE_FRAGMENT, 0, 0, 0);
  state.path_shader = make_shader(gpu_shaders::kGpu2dPath, gpu_shaders::kGpu2dPath_size,
                                  gpu_shaders::kGpu2dPathDxil, gpu_shaders::kGpu2dPathDxil_size,
                                  SDL_GPU_SHADERSTAGE_FRAGMENT, 4, 1, 1);
  state.layer_shader = make_shader(gpu_shaders::kGpu2dLayer, gpu_shaders::kGpu2dLayer_size,
                                   gpu_shaders::kGpu2dLayerDxil, gpu_shaders::kGpu2dLayerDxil_size,
                                   SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
  state.recolor_shader = make_shader(
      gpu_shaders::kGpu2dRecolor, gpu_shaders::kGpu2dRecolor_size, gpu_shaders::kGpu2dRecolorDxil,
      gpu_shaders::kGpu2dRecolorDxil_size, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
  state.blur_shader = make_shader(gpu_shaders::kGpu2dBlur, gpu_shaders::kGpu2dBlur_size,
                                  gpu_shaders::kGpu2dBlurDxil, gpu_shaders::kGpu2dBlurDxil_size,
                                  SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
  state.composite_shader =
      make_shader(gpu_shaders::kGpu2dComposite, gpu_shaders::kGpu2dComposite_size,
                  gpu_shaders::kGpu2dCompositeDxil, gpu_shaders::kGpu2dCompositeDxil_size,
                  SDL_GPU_SHADERSTAGE_FRAGMENT, 2, 0, 0);
  state.output_shader = make_shader(
      gpu_shaders::kGpu2dOutput, gpu_shaders::kGpu2dOutput_size, gpu_shaders::kGpu2dOutputDxil,
      gpu_shaders::kGpu2dOutputDxil_size, SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 1);
  state.blit_shader = make_shader(gpu_shaders::kGpu2dBlit, gpu_shaders::kGpu2dBlit_size,
                                  gpu_shaders::kGpu2dBlitDxil, gpu_shaders::kGpu2dBlitDxil_size,
                                  SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 0);
  state.tile_shader = make_shader(gpu_shaders::kGpu2dTile, gpu_shaders::kGpu2dTile_size,
                                  gpu_shaders::kGpu2dTileDxil, gpu_shaders::kGpu2dTileDxil_size,
                                  SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 0, 1);
  if (state.vertex_shader == nullptr || state.rect_vertex_shader == nullptr ||
      state.quad_shader == nullptr || state.glyph_shader == nullptr ||
      state.rect_shader == nullptr || state.rect_shader == nullptr ||
      state.rect_unclipped_shader == nullptr || state.path_shader == nullptr ||
      state.layer_shader == nullptr || state.recolor_shader == nullptr ||
      state.blur_shader == nullptr || state.composite_shader == nullptr ||
      state.output_shader == nullptr || state.blit_shader == nullptr ||
      state.tile_shader == nullptr) {
    Destroy(state);
    return false;
  }

  SDL_GPUSamplerCreateInfo sampler_info = {};
  sampler_info.min_filter = SDL_GPU_FILTER_LINEAR;
  sampler_info.mag_filter = SDL_GPU_FILTER_LINEAR;
  sampler_info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  sampler_info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  sampler_info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  sampler_info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  sampler_info.min_lod = 0.0f;
  sampler_info.max_lod = 0.0f;
  state.sampler_linear = SDL_CreateGPUSampler(state.device, &sampler_info);
  sampler_info.min_filter = SDL_GPU_FILTER_NEAREST;
  sampler_info.mag_filter = SDL_GPU_FILTER_NEAREST;
  state.sampler_nearest = SDL_CreateGPUSampler(state.device, &sampler_info);
  if (state.sampler_linear == nullptr || state.sampler_nearest == nullptr) {
    Destroy(state);
    return false;
  }

  if (!CreatePipelines(state, state.target_format)) {
    Destroy(state);
    return false;
  }
  if (!UploadWhite(state)) {
    Destroy(state);
    return false;
  }
  if (!UploadOutputVertices(state)) {
    Destroy(state);
    return false;
  }
  if (!InitializeView3D(state)) {
    Destroy(state);
    return false;
  }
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
