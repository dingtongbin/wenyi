// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_internal.h"

#include <cstdint>
#include <cstdlib>
#include <limits>

#include "gpu_glyph_atlas.h"
#include "gpu_tile.h"

namespace wenyi::gpu {
namespace {

void ReleaseCachedTexture(SDL_GPUDevice* device, SDL_GPUTexture** texture) {
  if (device != nullptr && texture != nullptr && *texture != nullptr) {
    SDL_ReleaseGPUTexture(device, *texture);
    *texture = nullptr;
  }
}

[[maybe_unused]] void ShutdownGpuAtExit() {
  GpuState& state = State();
  // When the application already called SDL_Quit, SDL has invalidated its
  // objects and SDL_DestroyGPUDevice is no longer safe to call. The OS reclaims
  // the warm device at process exit in that case.
  if ((SDL_WasInit(SDL_INIT_VIDEO) & SDL_INIT_VIDEO) == 0) {
    return;
  }
  std::lock_guard<std::mutex> lock(state.mutex);
  Destroy(state);
}

void ReleaseStreamBuffers(GpuState& state) {
  auto release = [&](StreamBuffer& stream) {
    if (stream.buffer != nullptr) {
      SDL_ReleaseGPUBuffer(state.device, stream.buffer);
      stream.buffer = nullptr;
    }
    if (stream.transfer != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, stream.transfer);
      stream.transfer = nullptr;
    }
    stream.capacity = 0;
  };
  for (StreamBuffer& stream : state.vertex_streams) {
    release(stream);
  }
  for (StreamBuffer& stream : state.segment_streams) {
    release(stream);
  }
}

}  // namespace

bool RegisterGpuExitHandler(GpuState& state) {
  if (state.exit_handler_registered) {
    return true;
  }
#if defined(_WIN32) && defined(WY_BUILDING_LIBRARY)
  // Windows invokes a DLL's atexit handlers during DLL_PROCESS_DETACH while
  // the loader lock is held. SDL's GPU device teardown is not safe in that
  // context and fail-fasts the process for hosts such as Go that exit through
  // ExitProcess instead of the DLL CRT. The OS reclaims the warm device during
  // process teardown, so skip registering the DLL exit handler on Windows.
  state.exit_handler_registered = true;
  return true;
#else
  if (std::atexit(ShutdownGpuAtExit) != 0) {
    return false;
  }
  state.exit_handler_registered = true;
  return true;
#endif
}

void ClearTextureCaches(GpuState& state) {
  if (state.device == nullptr) {
    return;
  }
  for (auto& entry : state.image_textures) {
    ReleaseCachedTexture(state.device, &entry.second);
  }
  for (auto& entry : state.glyph_textures) {
    ReleaseCachedTexture(state.device, &entry.second);
  }
  ReleaseGlyphAtlas(state);
  for (auto& entry : state.gradient_textures) {
    ReleaseCachedTexture(state.device, &entry.second);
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
  state.retained_snapshot = nullptr;
}

void ReleaseIdleGpuResources(GpuState& state) {
  if (state.device == nullptr) {
    state.owner_serial = 0;
    state.resource_generation = 0;
    return;
  }
  ClearTextureCaches(state);
  if (state.frame_target.texture != nullptr) {
    SDL_ReleaseGPUTexture(state.device, state.frame_target.texture);
  }
  state.frame_target = Target{};
  state.frame_width = 0;
  state.frame_height = 0;
  state.frame_valid = false;
  state.frame_analysis = {};
  state.cached_image = Image{};
  state.frame_fill_tiling = FillTilingStats{};
  state.frame_scratch = FrameScratch{};
  state.tile_hash_grid_scratch = TileHashGrid{};
  state.tile_range_work_scratch = {};
  state.tile_hash_cursor_scratch = {};
  state.tile_dirty_candidates_scratch = {};
  state.tile_dirty_scratch = {};
  ReleaseStreamBuffers(state);
  // A last context should not leave a claimed window behind even if the caller
  // destroyed the context before its manual surface.
  for (SDL_Window* window : state.surface_windows) {
    if (window != nullptr) {
      SDL_ReleaseWindowFromGPUDevice(state.device, window);
    }
  }
  state.surface_windows.clear();
  state.surface_configs.clear();
  // No surface remains, so drop the per-surface output mode. The working
  // target format and its pipelines stay warm for the next context; an HDR
  // output pipeline is bound to the old swapchain format and is released.
  if (state.output_pipeline != nullptr) {
    SDL_ReleaseGPUGraphicsPipeline(state.device, state.output_pipeline);
    state.output_pipeline = nullptr;
  }
  state.attached_window = nullptr;
  state.attached_output_mode = 0;
  state.attached_hdr = false;
  state.attached_target_format = state.target_format;
  state.attached_swapchain_format = state.target_format;
  ++state.output_format_generation;
  state.retained_snapshot = nullptr;
  state.swapchain_format = state.target_format;
  state.output_mode = 0;
  state.output_hdr = false;
  // Keep device, shaders, pipelines, samplers, white texture and static
  // upload/output buffers warm so a later context reuses them without
  // recompilation.
}

bool PrepareStreamBuffer(GpuState& state, StreamBuffer* stream, SDL_GPUBufferUsageFlags usage,
                         uint64_t bytes, void** mapped) {
  if (stream == nullptr || mapped == nullptr) {
    return false;
  }
  *mapped = nullptr;
  if (bytes == 0) {
    // A frame that needs no vertex slice still reuses an existing slot's
    // capacity instead of allocating a fresh stream buffer.
    if (stream->buffer != nullptr) {
      ++state.stream_buffer_reuses;
    }
    return true;
  }
  if (bytes > std::numeric_limits<Uint32>::max()) {
    return false;
  }
  if (stream->buffer == nullptr || stream->capacity < bytes) {
    uint32_t capacity = 64u * 1024u;
    while (capacity < bytes) {
      capacity *= 2u;
    }
    SDL_GPUBufferCreateInfo buffer_info = {};
    buffer_info.usage = usage;
    buffer_info.size = capacity;
    SDL_GPUBuffer* buffer = SDL_CreateGPUBuffer(state.device, &buffer_info);
    SDL_GPUTransferBufferCreateInfo transfer_info = {};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = capacity;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(state.device, &transfer_info);
    if (buffer == nullptr || transfer == nullptr) {
      if (buffer != nullptr) {
        SDL_ReleaseGPUBuffer(state.device, buffer);
      }
      if (transfer != nullptr) {
        SDL_ReleaseGPUTransferBuffer(state.device, transfer);
      }
      return false;
    }
    if (stream->buffer != nullptr) {
      // SDL defers destruction until submissions that used the old buffer
      // complete, so replacing a grown slot is safe.
      SDL_ReleaseGPUBuffer(state.device, stream->buffer);
    }
    if (stream->transfer != nullptr) {
      SDL_ReleaseGPUTransferBuffer(state.device, stream->transfer);
    }
    stream->buffer = buffer;
    stream->transfer = transfer;
    stream->capacity = capacity;
    ++state.stream_buffer_allocations;
  } else {
    ++state.stream_buffer_reuses;
  }
  *mapped = SDL_MapGPUTransferBuffer(state.device, stream->transfer, false);
  return *mapped != nullptr;
}

void RecordFrameUploads(SDL_GPUCommandBuffer* command, SDL_GPUTransferBuffer* vertex_transfer,
                        SDL_GPUBuffer* vertex_buffer, uint32_t vertex_bytes,
                        SDL_GPUTransferBuffer* segment_transfer, SDL_GPUBuffer* segment_buffer,
                        uint32_t segment_bytes, const std::vector<UploadTexture>& uploads) {
  if (command == nullptr || (vertex_bytes == 0 && segment_bytes == 0 && uploads.empty())) {
    return;
  }
  SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(command);
  if (copy == nullptr) {
    return;
  }
  if (vertex_bytes > 0 && vertex_transfer != nullptr && vertex_buffer != nullptr) {
    SDL_GPUTransferBufferLocation source = {};
    source.transfer_buffer = vertex_transfer;
    source.offset = 0;
    SDL_GPUBufferRegion destination = {};
    destination.buffer = vertex_buffer;
    destination.size = vertex_bytes;
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);
  }
  if (segment_bytes > 0 && segment_transfer != nullptr && segment_buffer != nullptr) {
    SDL_GPUTransferBufferLocation source = {};
    source.transfer_buffer = segment_transfer;
    source.offset = 0;
    SDL_GPUBufferRegion destination = {};
    destination.buffer = segment_buffer;
    destination.size = segment_bytes;
    SDL_UploadToGPUBuffer(copy, &source, &destination, false);
  }
  for (const UploadTexture& upload : uploads) {
    if (upload.texture == nullptr || upload.transfer == nullptr) {
      continue;
    }
    SDL_GPUTextureTransferInfo source = {};
    source.transfer_buffer = upload.transfer;
    source.offset = 0;
    source.pixels_per_row = upload.width;
    source.rows_per_layer = upload.height;
    SDL_GPUTextureRegion destination = {};
    destination.texture = upload.texture;
    destination.x = upload.x;
    destination.y = upload.y;
    destination.w = upload.width;
    destination.h = upload.height;
    destination.d = 1;
    SDL_UploadToGPUTexture(copy, &source, &destination, false);
  }
  SDL_EndGPUCopyPass(copy);
}

}  // namespace wenyi::gpu
