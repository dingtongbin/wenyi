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
