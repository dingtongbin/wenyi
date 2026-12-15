// SPDX-FileCopyrightText: 2026 dingtongbin
// SPDX-License-Identifier: Apache-2.0
#include "gpu_internal.h"

#include <cstdint>
#include <limits>

namespace wenyi::gpu {

bool PrepareStreamBuffer(GpuState& state, StreamBuffer* stream, SDL_GPUBufferUsageFlags usage,
                         uint64_t bytes, void** mapped) {
  if (stream == nullptr || mapped == nullptr) {
    return false;
  }
  *mapped = nullptr;
  if (bytes == 0) {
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

}  // namespace wenyi::gpu
